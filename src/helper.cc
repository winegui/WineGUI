/**
 * Copyright (c) 2019-2025 WineGUI
 *
 * \file    helper.cc
 * \brief   Provide some helper methods for Bottle Manager and CLI interaction
 * \author  Melroy van den Berg <melroy@melroy.org>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as
 * published by the Free Software Foundation, either version 3 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#include "helper.h"
#include "wine_defaults.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <giomm/file.h>
#include <glib.h>
#include <glibmm/fileutils.h>
#include <glibmm/keyfile.h>
#include <glibmm/miscutils.h>
#include <glibmm/shell.h>
#include <glibmm/spawn.h>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <pwd.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdexcept>
#include <stdio.h>
#include <string_view>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <time.h>
#include <tuple>
#include <unistd.h>

extern char** environ;

static const std::vector<std::string> wineGuiDataDirs{Glib::get_user_data_dir(), "winegui"}; /*!< WineGUI data directory path */
static const string WineGuiDataDir = Glib::build_path(G_DIR_SEPARATOR_S, wineGuiDataDirs);

static const std::vector<std::string> defaultWineDir{Glib::get_home_dir(), ".wine"}; /*!< Default Wine bottle location */
static const string DefaultBottleWineDir = Glib::build_path(G_DIR_SEPARATOR_S, defaultWineDir);

// Wine & Winetricks exec
static const string WineExecutable = "wine";             /*!< Currently expect to be installed globally */
static const string WineExecutable64 = "wine64";         /*!< Currently expect to be installed globally */
static const string WineServerExecutable = "wineserver"; /*!< Currently expect to be installed globally */
static const string WinetricksExecutable =
    Glib::build_filename(WineGuiDataDir, "winetricks"); /*!< winetricks shall be located within the WineGUI data directory */

// Reg files
static const string SystemReg = "system.reg";
static const string UserReg = "user.reg";
// static const string UserdefReg = "userdef.reg";

// In-memory cache of registry file contents (pre-split into lines), keyed by absolute file path.
// This avoids re-reading the same user.reg/system.reg from disk multiple times during a single
// bottle enumeration pass. Every lookup re-validates the entry against the file's current
// mtime + size (a single stat() call, no file read), so the cache can never serve data that
// changed on disk. Registry files are also rewritten outside WineGUI (winetricks, running
// Windows programs, regedit, manual edits). On top of that the cache is cleared at the start &
// end of every bottle refresh (see BottleManager::update_config_and_bottles) and invalidated
// per-prefix by the reg mutating setters, keeping it empty at rest.
struct RegFileCacheEntry
{
  struct timespec mtime;
  off_t size;
  std::shared_ptr<const std::vector<std::string>> lines;
};
static std::map<std::string, RegFileCacheEntry> reg_file_cache;
static std::mutex reg_file_cache_mutex;

static std::optional<string> get_legacy_shortcut_command(const string& exec_line)
{
  for (const string marker : {" start /unix \"", " start \""})
  {
    const size_t command_start = exec_line.rfind(marker);
    if (command_start != string::npos && exec_line.ends_with('"'))
      return exec_line.substr(command_start + marker.size(), exec_line.size() - command_start - marker.size() - 1);
  }
  return std::nullopt;
}

// Reg keys
static const string RegKeyName9x = "[Software\\\\Microsoft\\\\Windows\\\\CurrentVersion]";
static const string RegKeyNameNT = "[Software\\\\Microsoft\\\\Windows NT\\\\CurrentVersion]";
static const string RegKeyType = "[System\\\\CurrentControlSet\\\\Control\\\\ProductOptions]";
static const string RegKeyType2 = "[System\\\\ControlSet001\\\\Control\\\\ProductOptions]"; // Second location
static const string RegKeyWine = "[Software\\\\Wine]";
static const string RegKeyAudio = "[Software\\\\Wine\\\\Drivers]";
static const string RegKeyVirtualDesktop = "[Software\\\\Wine\\\\Explorer]";
static const string RegKeyVirtualDesktopResolution = "[Software\\\\Wine\\\\Explorer\\\\Desktops]";
static const string RegKeyDllOverrides = "[Software\\\\Wine\\\\DllOverrides]";
static const string RegKeyMenuFiles = "[Software\\\\Wine\\\\MenuFiles]";

// Reg names
static const string RegNameNTVersion = "CurrentVersion";
// static const string RegNameNTBuild = "CurrentBuild";
static const string RegNameNTBuildNumber = "CurrentBuildNumber";
static const string RegName9xVersion = "VersionNumber";
static const string RegNameProductType = "ProductType";
static const string RegNameWindowsVersion = "Version";
static const string RegNameAudio = "Audio";
static const string RegNameVirtualDesktop = "Desktop";
static const string RegNameVirtualDesktopDefault = "Default";

// Reg (sub-)values
static const string RegValueMenu = "\\Start Menu\\";
static const string RegValueDesktop = "\\Desktop\\";

// Other files
static const string UpdateTimestamp = ".update-timestamp";

static bool is_wine_background_process(const std::filesystem::path& process_path)
{
  std::ifstream command_line(process_path / "cmdline", std::ios::binary);
  string executable;
  if (!command_line || !std::getline(command_line, executable, '\0'))
    return false;

  std::ranges::replace(executable, '\\', '/');
  string process_name = std::filesystem::path(executable).filename();
  std::ranges::transform(process_name, process_name.begin(), [](unsigned char character) { return std::tolower(character); });
  if (process_name.starts_with("wineserver") || process_name == "services.exe" || process_name == "winedevice.exe" ||
      process_name == "plugplay.exe" || process_name == "rpcss.exe" || process_name == "svchost.exe")
    return true;

  if (process_name == "explorer.exe")
  {
    string argument;
    while (std::getline(command_line, argument, '\0'))
    {
      std::ranges::transform(argument, argument.begin(), [](unsigned char character) { return std::tolower(character); });
      if (argument.starts_with("/desktop"))
        return true;
    }
  }
  return false;
}

/**
 * \brief Windows version table to convert Windows version in registry to BottleType Windows enum value.
 *  Source: https://gitlab.winehq.org/wine/wine/-/blob/master/programs/winecfg/appdefaults.c#L51
 *
 * \note Don't forget to update the hardcoded WindowsStructSize below!!
 */
static const struct
{
  const BottleTypes::Windows windows = BottleTypes::Windows::Unknown;
  const string version;
  const string versionNumber;
  const string buildNumber;
  const string productType;
} WindowsVersions[] = {{BottleTypes::Windows::Windows11, "win11", "10.0", "22000", "WinNT"},
                       {BottleTypes::Windows::Windows10, "win10", "10.0", "19045", "WinNT"}, // Newer build number for Windows 10
                       {BottleTypes::Windows::Windows10, "win10", "10.0", "19043", "WinNT"}, // In older Wine versions the build number is 19043
                       {BottleTypes::Windows::Windows81, "win81", "6.3", "9600", "WinNT"},
                       {BottleTypes::Windows::Windows8, "win8", "6.2", "9200", "WinNT"},
                       {BottleTypes::Windows::Windows2008R2, "win2008r2", "6.1", "7601", "ServerNT"},
                       {BottleTypes::Windows::Windows7, "win7", "6.1", "7601", "WinNT"},
                       {BottleTypes::Windows::Windows2008, "win2008", "6.0", "6002", "ServerNT"},
                       {BottleTypes::Windows::WindowsVista, "vista", "6.0", "6002", "WinNT"},
                       {BottleTypes::Windows::Windows2003, "win2003", "5.2", "3790", "ServerNT"},
                       {BottleTypes::Windows::WindowsXP, "winxp64", "5.2", "3790", "WinNT"}, // 64-bit
                       {BottleTypes::Windows::WindowsXP, "winxp", "5.1", "2600", "WinNT"},   // 32-bit
                       {BottleTypes::Windows::Windows2000, "win2k", "5.0", "2195", "WinNT"},
                       {BottleTypes::Windows::WindowsME, "winme", "4.90", "3000", ""},
                       {BottleTypes::Windows::Windows98, "win98", "4.10", "2222", ""},
                       {BottleTypes::Windows::Windows95, "win95", "4.0", "950", ""},
                       {BottleTypes::Windows::WindowsNT40, "nt40", "4.0", "1381", "WinNT"},
                       {BottleTypes::Windows::WindowsNT351, "nt351", "3.51", "1057", "WinNT"},
                       {BottleTypes::Windows::Windows31, "win31", "3.10", "0", ""},
                       {BottleTypes::Windows::Windows30, "win30", "3.0", "0", ""},
                       {BottleTypes::Windows::Windows20, "win20", "2.0", "0", ""}};

//// Size of Windows Versions struct, see above!
static const unsigned int WindowsStructSize = 21;

/// Meyers Singleton
Helper::Helper() = default;
/// Destructor
Helper::~Helper() = default;

/**
 * \brief Get singleton instance
 * \return Helper reference (singleton)
 */
Helper& Helper::get_instance()
{
  static Helper instance;
  return instance;
}

/****************************************************************************
 *  Public methods                                                          *
 ****************************************************************************/

// Keep storage validation identical when saving preferences and opening a saved location.
void Helper::prepare_machine_storage(const string& path)
{
  if (!std::filesystem::path(path).is_absolute())
    throw std::runtime_error("Enter an absolute path for the machine storage folder.");

  std::error_code error;
  std::filesystem::create_directories(path, error);
  if (error)
    throw std::runtime_error("Could not open or create the machine storage folder:\n" + path + "\n\n" + error.message());
  if (access(path.c_str(), R_OK | X_OK) != 0)
    throw std::runtime_error("WineGUI cannot read the machine storage folder:\n" + path);
}

/**
 * \brief Get the bottle directories within the given path. Depending on the input parameter also add the default Wine bottle (at: ~/.wine).
 * Bottles are sorted alphabetically.
 * \param[in] dir_path Path in which we look for the bottles sub-directories
 * \param[in] display_default_wine_machine If set to true, also add the default Wine bottle to the list of bottle paths
 * \return List of full path (string) of the found directories plus ~/.wine
 */
vector<string> Helper::get_bottles_paths(const string& dir_path, bool display_default_wine_machine)
{
  vector<string> list;
  list.reserve(50);
  Glib::Dir dir(dir_path);
  auto name = dir.read_name();

  while (!name.empty())
  {
    auto path = Glib::build_filename(dir_path, name);
    // Discovery runs before loading winegui.ini, which can create or migrate it.
    if (is_wine_prefix_initialized(path))
    {
      list.emplace_back(path);
    }
    name = dir.read_name();
  }

  // Sort alphabetically (case insensitive)
  std::sort(list.begin(), list.end(), [](const string& a, const string& b)
            { return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) { return toupper(x) < toupper(y); }); });

  // Add default wine bottle to the end, if enabled by settings and if directory is present
  if (display_default_wine_machine && is_wine_prefix_initialized(DefaultBottleWineDir))
  {
    list.emplace_back(DefaultBottleWineDir);
  }

  return list;
}

/**
 * \brief Run any program with only setting the WINEPREFIX env variable (run this method async).
 * Returns stdout output. Redirect stderr to stdout (2>&1), if you want stderr as well.
 * Improvement/TODO: We could now also log the output from the program into a GUI console window.
 * \param[in] prefix_path The path to wine bottle
 * \param[in] debug_log_level Debug log level
 * \param[in] program Program that gets executed (ideally full path)
 * \param[in] working_directory Working directory of where the program will be executed
 * \param[in] give_error Inform user when application exit with non-zero exit code
 * \param[in] stderr_output Also output stderr (together with stout)
 * \param[in] env_vars Array of environment variables to set
 * \param[out] exit_code (Optionally) Retrieve the exit code of the program (only set when give_error is false)
 * \return Terminal stdout output
 */
string Helper::run_program(const string& prefix_path,
                           int debug_log_level,
                           const string& program,
                           const string& working_directory,
                           const vector<pair<string, string>>& env_vars,
                           bool give_error,
                           bool stderr_output,
                           int* exit_code)
{
  string output;

  string debug = (debug_log_level != 1) ? "WINEDEBUG=" + Helper::log_level_to_winedebug_string(debug_log_level) + " " : "";
  string exec_program = (stderr_output) ? program + " 2>&1" : program;
  string change_directory = working_directory.empty() ? "" : "cd \"" + working_directory + "\" && ";
  string env_vars_str(debug + "WINEPREFIX=" + shell_quote(prefix_path) + " ");

  // Convert key/value pair to string, append to env_vars_str
  for (const auto& [key, value] : env_vars)
  {
    env_vars_str += key + "=" + shell_quote(value) + " ";
  }

  string command = change_directory + env_vars_str + exec_program;
  if (give_error)
  {
    // Execute the command that also shows an error message to the user when exit code is non-zero
    output = exec_error_message(command);
  }
  else
  {
    // No error message when exit code is non-zero, but we can still return the output and log to disk (if logging is enabled)
    const auto& [exit_code_value, output_value] = exec(command);
    if (exit_code != nullptr)
    {
      *exit_code = exit_code_value;
    }
    output = output_value;
  }
  return output;
}

static std::optional<BottleTypes::Bit>
system_bitness(const string& prefix, const string& bin, std::optional<BottleTypes::Bit> creation_bit = std::nullopt)
{
  // wineboot can return before the initial registry headers are visible.
  if (creation_bit)
    return creation_bit;
  if (!bin.empty() || prefix.empty() ||
      (!Helper::file_exists(Glib::build_filename(prefix, SystemReg)) && !Helper::file_exists(Glib::build_filename(prefix, UserReg))))
    return std::nullopt;
  return Helper::get_windows_bitness(prefix);
}

/**
 * \brief Run a Windows program under Wine (run this method async).
 * Returns stdout output. Redirect stderr to stdout (2>&1), if you want stderr as well.
 * \param[in] wine_64_bit If true use Wine 64-bit binary, false use 32-bit binary
 * \param[in] prefix_path The path to bottle wine directory
 * \param[in] debug_log_level Debug log level
 * \param[in] program Program/executable that will be executed (be sure your application executable is between
 * brackets in case of spaces)
 * \param[in] working_directory Working directory of where the program will be executed
 * \param[in] give_error Inform user when application exit with non-zero exit code
 * \param[in] stderr_output Also output stderr (together with stout)
 * \param[in] env_vars Array of environment variables to set
 * \param[in] wine_bin_path Path to Wine binary
 * \param[out] exit_code (Optionally) Retrieve the exit code of the program (only set when give_error is false)
 * \return Terminal stdout output
 */
string Helper::run_program_under_wine(bool wine_64_bit,
                                      const string& prefix_path,
                                      int debug_log_level,
                                      const string& program,
                                      const string& working_directory,
                                      const vector<pair<string, string>>& env_vars,
                                      bool give_error,
                                      bool stderr_output,
                                      const string& wine_bin_path,
                                      int* exit_code,
                                      int cpu_core_limit,
                                      std::optional<BottleTypes::Bit> creation_bit)
{
  if (is_geproton_runner(wine_bin_path))
  {
    if (get_windows_bitness(prefix_path) == BottleTypes::Bit::win32)
      throw std::runtime_error("GE-Proton supports only 64-bit WineGUI bottles. Use a regular Wine runner for a true 32-bit bottle.");
    require_umu_available();
  }
  const auto bit = system_bitness(prefix_path, wine_bin_path, creation_bit);
  string runner_program;
  if (program.starts_with("winetricks "))
    runner_program = build_winetricks_command(wine_bin_path, program.substr(string("winetricks ").size()), wine_64_bit, bit);
  else
    runner_program = build_runner_command(wine_64_bit, wine_bin_path, program, bit);
  runner_program = apply_cpu_core_limit(runner_program, cpu_core_limit);
  return Helper::run_program(prefix_path, debug_log_level, runner_program, working_directory, env_vars, give_error, stderr_output, exit_code);
}

// Watch the launcher itself. Inherited pipes can outlive it by hours.
using LaunchCompletion = std::function<void(const string&)>;

static void on_launcher_exit(GPid pid, int status, gpointer data)
{
  Glib::spawn_close_pid(pid);
  const auto& complete = *static_cast<LaunchCompletion*>(data);
  if (!WIFEXITED(status))
    complete("The Wine launcher was terminated.");
  else if (WEXITSTATUS(status) != 0)
    complete("The Wine launcher exited with code " + std::to_string(WEXITSTATUS(status)) + ".");
  else
    complete({});
}

/**
 * \brief Launch a long-running Wine application without capturing pipes owned by Wine descendants.
 */
void Helper::launch_program_under_wine(bool wine_64_bit,
                                       const string& prefix_path,
                                       int debug_log_level,
                                       const string& program,
                                       const string& working_directory,
                                       const vector<pair<string, string>>& env_vars,
                                       bool debug_logging,
                                       bool stderr_output,
                                       const string& wine_bin_path,
                                       int cpu_core_limit,
                                       LaunchCompletion complete)
{
  if (is_geproton_runner(wine_bin_path))
  {
    if (get_windows_bitness(prefix_path) == BottleTypes::Bit::win32)
      throw std::runtime_error("GE-Proton supports only 64-bit WineGUI bottles. Use a regular Wine runner for a true 32-bit bottle.");
    require_umu_available();
  }

  string runner_program =
      apply_cpu_core_limit(build_runner_command(wine_64_bit, wine_bin_path, program, system_bitness(prefix_path, wine_bin_path)), cpu_core_limit);
  string command = (debug_log_level != 1) ? "WINEDEBUG=" + log_level_to_winedebug_string(debug_log_level) + " " : "";
  command += "WINEPREFIX=" + shell_quote(prefix_path) + " ";
  for (const auto& [key, value] : env_vars)
    command += key + "=" + shell_quote(value) + " ";
  command += runner_program;

  if (debug_logging)
  {
    command += " >> " + shell_quote(get_log_file_path(prefix_path));
    command += stderr_output ? " 2>&1" : " 2>/dev/null";
  }
  else
  {
    command += " >/dev/null 2>&1";
  }

  auto flags = Glib::SpawnFlags::STDOUT_TO_DEV_NULL | Glib::SpawnFlags::STDERR_TO_DEV_NULL | Glib::SpawnFlags::STDIN_FROM_DEV_NULL;
  if (complete)
    flags |= Glib::SpawnFlags::DO_NOT_REAP_CHILD;
  Glib::Pid pid = 0;
  Glib::spawn_async(working_directory, {"/bin/sh", "-c", command}, flags, {}, &pid);
  if (complete)
    g_child_watch_add_full(G_PRIORITY_DEFAULT, pid, on_launcher_exit, new LaunchCompletion(std::move(complete)),
                           [](gpointer data) { delete static_cast<LaunchCompletion*>(data); });
}

/**
 * \brief Write/append logging to WineGUI log file
 * \param logging_bottle_prefix Wine Bottle prefix location
 * \param logging Logging data
 */
void Helper::write_to_log_file(const string& logging_bottle_prefix, const string& logging)
{
  string log_path = Helper::get_log_file_path(logging_bottle_prefix);
  auto file = Gio::File::create_for_path(log_path);
  try
  {
    auto output = file->append_to(Gio::File::CreateFlags::NONE);
    output->write(logging);
  }
  catch (const Glib::Error& ex)
  {
    std::cerr << "Error: Couldn't write debug logging to log file. Error " << ex.what() << std::endl;
  }
}

/**
 * \brief Retrieve wineGUI log file path of provided bottle prefix
 * \param logging_bottle_prefix Wine Bottle prefix location
 * \return log file path
 */
string Helper::get_log_file_path(const string& logging_bottle_prefix)
{
  return Glib::build_filename(logging_bottle_prefix, "winegui.log");
}

/**
 * \brief Blocking wait (with timeout functionality) until wineserver is terminated.
 * \param[in] prefix_path The path to bottle wine directory
 * \param[in] wine_bin_path (Optionally) Path to a custom Wine binary directory; its wineserver is used when present
 */
WineServerWaitResult Helper::wait_until_wineserver_is_terminated(const string& prefix_path,
                                                                 const string& wine_bin_path,
                                                                 std::chrono::milliseconds timeout,
                                                                 std::optional<BottleTypes::Bit> creation_bit)
{
  // Proton owns wineserver lifecycle inside its managed runtime. Never call the embedded
  // GE-Proton wineserver outside that supported environment.
  if (is_geproton_runner(wine_bin_path))
    return WineServerWaitResult::Exited;
  // Use the wineserver that belongs to the bottle's custom Wine build (if any),
  // the system wineserver might be a different (incompatible) version
  string wineserver_executable;
  try
  {
    wineserver_executable = wine_bin_path.empty() ? resolve_wine(false, "", system_bitness(prefix_path, wine_bin_path, creation_bit)).server
                                                  : get_wineserver_executable_location(wine_bin_path);
  }
  catch (const std::runtime_error&)
  {
    return WineServerWaitResult::LaunchFailed;
  }
  std::vector<string> environment_storage;
  for (char** variable = environ; variable != nullptr && *variable != nullptr; ++variable)
  {
    const std::string_view entry(*variable);
    if (!entry.starts_with("WINEPREFIX=") && !(creation_bit && entry.starts_with("WINEARCH=")))
      environment_storage.emplace_back(*variable);
  }
  environment_storage.emplace_back("WINEPREFIX=" + prefix_path);
  if (creation_bit)
    environment_storage.emplace_back(*creation_bit == BottleTypes::Bit::win32 ? "WINEARCH=win32" : "WINEARCH=win64");
  std::vector<char*> environment;
  environment.reserve(environment_storage.size() + 1);
  std::transform(environment_storage.begin(), environment_storage.end(), std::back_inserter(environment),
                 [](const string& variable) { return const_cast<char*>(variable.c_str()); });
  environment.push_back(nullptr);

  posix_spawn_file_actions_t file_actions;
  if (posix_spawn_file_actions_init(&file_actions) != 0)
    return WineServerWaitResult::LaunchFailed;
  const int dev_null = open("/dev/null", O_RDWR);
  if (dev_null < 0)
  {
    posix_spawn_file_actions_destroy(&file_actions);
    return WineServerWaitResult::LaunchFailed;
  }
  posix_spawn_file_actions_adddup2(&file_actions, dev_null, STDIN_FILENO);
  posix_spawn_file_actions_adddup2(&file_actions, dev_null, STDOUT_FILENO);
  posix_spawn_file_actions_adddup2(&file_actions, dev_null, STDERR_FILENO);
  posix_spawn_file_actions_addclose(&file_actions, dev_null);

  pid_t child_pid = -1;
  std::array<char*, 3> arguments{const_cast<char*>(wineserver_executable.c_str()), const_cast<char*>("-w"), nullptr};
  const int spawn_result = posix_spawnp(&child_pid, wineserver_executable.c_str(), &file_actions, nullptr, arguments.data(), environment.data());
  close(dev_null);
  posix_spawn_file_actions_destroy(&file_actions);
  if (spawn_result != 0)
    return WineServerWaitResult::LaunchFailed;

  const auto deadline = std::chrono::steady_clock::now() + timeout;
  int status = 0;
  while (std::chrono::steady_clock::now() < deadline)
  {
    const pid_t wait_result = waitpid(child_pid, &status, WNOHANG);
    if (wait_result == child_pid)
      return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? WineServerWaitResult::Exited : WineServerWaitResult::LaunchFailed;
    if (wait_result < 0)
      return WineServerWaitResult::LaunchFailed;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }

  kill(child_pid, SIGTERM);
  const auto terminate_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
  while (std::chrono::steady_clock::now() < terminate_deadline)
  {
    const pid_t wait_result = waitpid(child_pid, &status, WNOHANG);
    if (wait_result == child_pid)
    {
      std::cout << "INFO: Time-out of wineserver wait command triggered (wineserver is still running..)" << std::endl;
      return WineServerWaitResult::TimedOut;
    }
    if (wait_result < 0)
      return WineServerWaitResult::LaunchFailed;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  kill(child_pid, SIGKILL);
  if (waitpid(child_pid, &status, 0) < 0)
    return WineServerWaitResult::LaunchFailed;
  std::cout << "INFO: Time-out of wineserver wait command triggered (wineserver is still running..)" << std::endl;
  return WineServerWaitResult::TimedOut;
}

// Stop early for a single edit safeguard, or gather a snapshot for the machine list.
template <typename Visit> static void visit_wine_prefixes(bool include_background, Visit visit)
{
  std::error_code error;
  std::filesystem::directory_iterator entry("/proc", std::filesystem::directory_options::skip_permission_denied, error);
  const std::filesystem::directory_iterator end;
  while (!error && entry != end)
  {
    const std::filesystem::path process_path = entry->path();
    entry.increment(error);
    if (error)
    {
      error.clear();
      continue;
    }
    const string pid = process_path.filename();
    if (pid.empty() || !std::ranges::all_of(pid, [](unsigned char character) { return std::isdigit(character); }))
      continue;
    std::ifstream environment(process_path / "environ", std::ios::binary);
    if (!environment)
      continue;
    string variable;
    while (std::getline(environment, variable, '\0'))
    {
      if (!variable.starts_with("WINEPREFIX="))
        continue;
      if ((include_background || !is_wine_background_process(process_path)) && visit(variable.substr(11)))
        return;
      break;
    }
  }
}

bool Helper::has_running_wine_application(const string& prefix_path, bool include_background)
{
  bool found = false;
  visit_wine_prefixes(include_background,
                      [&](const string& path)
                      {
                        found = path == prefix_path;
                        return found;
                      });
  return found;
}

std::set<string> Helper::running_prefixes()
{
  std::set<string> result;
  visit_wine_prefixes(false,
                      [&](const string& path)
                      {
                        result.insert(path);
                        return false;
                      });
  return result;
}

/**
 * \brief Determine which type of wine executable to use
 * \return -1 on failure, 0 on 32-bit, 1 on 64-bit wine executable
 */
int Helper::determine_wine_executable()
{
  // Prefer the unified binary when both are installed.
  if (!Glib::find_program_in_path(WineExecutable).empty())
    return 0;
  return Glib::find_program_in_path(WineExecutable64).empty() ? -1 : 1;
}

// Basic launcher lookup for runner discovery, before a bottle is selected.
string Helper::get_wine_executable_location(bool prefer_wine64, const string& wine_bin_path)
{
  if (!wine_bin_path.empty())
  {
    if (is_geproton_runner(wine_bin_path))
      throw std::runtime_error("GE-Proton must be launched through umu-run, not through its embedded Wine binary.");
    string wine_path = Glib::build_path(G_DIR_SEPARATOR_S, {wine_bin_path, WineExecutable});
    string wine64_path = Glib::build_path(G_DIR_SEPARATOR_S, {wine_bin_path, WineExecutable64});
    // When the user prefers wine64, use it only if the runner actually ships it; otherwise gracefully
    // fall back to the unified "wine" binary (which handles both 32-bit and 64-bit prefixes anyway).
    if (prefer_wine64 && file_exists(wine64_path))
    {
      return wine64_path;
    }
    // Default: prefer the unified "wine" binary, falling back to "wine64" only when no "wine" exists
    if (file_exists(wine_path))
    {
      return wine_path;
    }
    return wine64_path;
  }
  if (prefer_wine64 && !Glib::find_program_in_path(WineExecutable64).empty())
    return WineExecutable64;
  return WineExecutable;
}

/**
 * \brief Retrieve the Wineserver executable (full path if applicable)
 * \param wine_bin_path (Optionally) Custom Wine binary directory; its wineserver is returned when present
 * \return Wineserver binary location
 */
string Helper::get_wineserver_executable_location(const string& wine_bin_path)
{
  if (!wine_bin_path.empty())
  {
    if (is_geproton_runner(wine_bin_path))
      throw std::runtime_error("GE-Proton wineserver lifecycle is managed by umu-run.");
    string wineserver_path = Glib::build_path(G_DIR_SEPARATOR_S, {wine_bin_path, WineServerExecutable});
    if (file_exists(wineserver_path) && access(wineserver_path.c_str(), X_OK) == 0)
      return wineserver_path;
    throw std::runtime_error("The selected Wine installation has no executable wineserver: " + wineserver_path +
                             "\nReinstall this runner or select another Wine installation.");
  }
  return WineServerExecutable;
}

/**
 * \brief Check whether a configured binary directory belongs to a complete GE-Proton compatibility tool.
 */
bool Helper::is_geproton_runner(const string& wine_bin_path)
{
  return find_geproton_root(wine_bin_path).has_value();
}

/**
 * \brief Check for the complete compatibility-tool layout required to launch GE-Proton through UMU.
 */
bool Helper::is_geproton_layout(const string& runner_dir)
{
  const std::filesystem::path root(runner_dir);
  std::error_code error_code;
  return std::filesystem::is_regular_file(root / "proton", error_code) && std::filesystem::is_regular_file(root / "toolmanifest.vdf", error_code) &&
         std::filesystem::is_regular_file(root / "files" / "bin" / "wine", error_code);
}

/**
 * \brief Resolve a legacy GE-Proton files/bin setting back to its compatibility-tool root.
 */
std::optional<string> Helper::find_geproton_root(const string& wine_bin_path)
{
  if (wine_bin_path.empty())
    return std::nullopt;
  std::error_code error_code;
  std::filesystem::path bin_dir = std::filesystem::weakly_canonical(std::filesystem::path(wine_bin_path), error_code);
  if (error_code)
    bin_dir = std::filesystem::path(wine_bin_path).lexically_normal();
  if (bin_dir.filename() != "bin" || bin_dir.parent_path().filename() != "files")
    return std::nullopt;
  const std::filesystem::path root = bin_dir.parent_path().parent_path();
  if (!is_geproton_layout(root.string()))
    return std::nullopt;
  return root.string();
}

/**
 * \brief Return WineGUI's stable private Proton launcher path.
 */
string Helper::get_umu_executable_location()
{
  return Glib::build_filename(WineGuiDataDir, "umu", "umu-run");
}

/**
 * \brief Check whether WineGUI's private Proton launcher is available.
 */
bool Helper::is_umu_available()
{
  const string executable = get_umu_executable_location();
  return file_exists(executable) && access(executable.c_str(), X_OK) == 0;
}

/**
 * \brief Refuse unsupported direct GE-Proton execution when UMU is unavailable.
 */
void Helper::require_umu_available()
{
  if (!is_umu_available())
  {
    throw std::runtime_error("WineGUI could not prepare GE-Proton support.\n\nCheck your internet connection and try again.");
  }
}

/**
 * \brief Quote one value for the existing shell-based command execution layer.
 */
string Helper::shell_quote(const string& value)
{
  string quoted = "'";
  for (const char character : value)
  {
    if (character == '\'')
      quoted += "'\\''";
    else
      quoted += character;
  }
  quoted += "'";
  return quoted;
}

static const string clean_runner_environment = "env -u WINE -u WINESERVER -u WINELOADER ";

string Helper::runner_environment(const WineExecutables& wine)
{
  return clean_runner_environment + "WINE=" + shell_quote(wine.loader) + " WINELOADER=" + shell_quote(wine.loader) +
         " WINESERVER=" + shell_quote(wine.server) + " ";
}

string Helper::build_runner_environment(bool prefer_wine64, const string& wine_bin_path, std::optional<BottleTypes::Bit> bit)
{
  if (is_geproton_runner(wine_bin_path))
    return clean_runner_environment;
  return runner_environment(resolve_wine(prefer_wine64, wine_bin_path, bit));
}

string Helper::build_runner_command(bool prefer_wine64, const string& wine_bin_path, const string& program, std::optional<BottleTypes::Bit> bit)
{
  if (const std::optional<string> proton_root = find_geproton_root(wine_bin_path))
  {
    // UMU supplies the safe generic defaults (GAMEID=umu-default, no store) when WineGUI's
    // existing bottle environment-variable configuration does not provide an override.
    // `run` preserves WineGUI's ability to launch multiple processes in one bottle. UMU's
    // waitforexitandrun default blocks each subsequent launch until wineserver exits.
    return build_runner_environment(false, wine_bin_path) + "PROTONPATH=" + shell_quote(proton_root.value()) + " PROTON_VERB=run " +
           shell_quote(get_umu_executable_location()) + " " + program;
  }
  const auto wine = resolve_wine(prefer_wine64, wine_bin_path, bit);
  return runner_environment(wine) + shell_quote(wine.loader) + " " + program;
}

string Helper::build_wine_launch_command(const string& command, bool is_msi_file)
{
  if (is_msi_file)
    return "msiexec /i " + shell_quote(command);

  return command.starts_with('/') ? "start /unix " + shell_quote(command) : "start " + shell_quote(command);
}

/**
 * \brief Build a winetricks command for the selected runner.
 */
string Helper::build_winetricks_command(const string& wine_bin_path, const string& arguments, bool prefer_wine64, std::optional<BottleTypes::Bit> bit)
{
  if (const std::optional<string> proton_root = find_geproton_root(wine_bin_path))
  {
    // UMU recognizes `winetricks` as a special native tool and chooses the correct Proton
    // verb itself. Forcing runinprefix makes Proton treat the shell script as a Windows
    // executable on a fresh invocation. UMU will still re-enter an active prefix container.
    return build_runner_environment(false, wine_bin_path) + "PROTONPATH=" + shell_quote(proton_root.value()) + " " +
           shell_quote(get_umu_executable_location()) + " winetricks " + arguments;
  }
  const auto script = get_winetricks_location();
  if (script.empty())
    throw std::runtime_error("Winetricks is unavailable. Wait for the download to finish or check your connection and restart WineGUI.");
  const auto wine = resolve_wine(prefer_wine64, wine_bin_path, bit);
  string environment = runner_environment(wine);
  // Winetricks inspects the ELF class to distinguish classic and new WoW64.
  if (!wine.loader_binary.empty())
    environment += "WINE_BIN=" + shell_quote(wine.loader_binary) + " ";
  return environment + shell_quote(script) + " " + arguments;
}

vector<int> Helper::get_allowed_cpu_ids()
{
  cpu_set_t affinity;
  CPU_ZERO(&affinity);
  if (sched_getaffinity(0, sizeof(affinity), &affinity) != 0)
    throw std::runtime_error("WineGUI could not determine the CPUs permitted by the operating system.");

  vector<int> cpu_ids;
  for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu)
  {
    if (CPU_ISSET(cpu, &affinity))
      cpu_ids.push_back(cpu);
  }
  if (cpu_ids.empty())
    throw std::runtime_error("WineGUI was not permitted to run on any CPU.");
  return cpu_ids;
}

string Helper::format_cpu_list(const vector<int>& allowed_cpu_ids, int cpu_core_limit)
{
  if (cpu_core_limit <= 0)
    return "";
  if (allowed_cpu_ids.empty())
    throw std::runtime_error("WineGUI was not permitted to run on any CPU.");

  const size_t selected_count = std::min(static_cast<size_t>(cpu_core_limit), allowed_cpu_ids.size());
  string result;
  for (size_t index = 0; index < selected_count;)
  {
    const int range_start = allowed_cpu_ids.at(index);
    int range_end = range_start;
    while (index + 1 < selected_count && allowed_cpu_ids.at(index + 1) == range_end + 1)
      range_end = allowed_cpu_ids.at(++index);
    if (!result.empty())
      result += ',';
    result += std::to_string(range_start);
    if (range_end != range_start)
      result += '-' + std::to_string(range_end);
    ++index;
  }
  return result;
}

/**
 * \brief Return the requested CPU limit only when it excludes at least one permitted CPU.
 * A limit equal to or larger than the permitted CPU count provides no restriction, so it
 * must not add a taskset wrapper.
 */
int Helper::get_effective_cpu_core_limit(int cpu_core_limit)
{
  if (cpu_core_limit <= 0)
    return 0;

  const size_t allowed_cpu_count = get_allowed_cpu_ids().size();
  return static_cast<size_t>(cpu_core_limit) < allowed_cpu_count ? cpu_core_limit : 0;
}

string Helper::apply_cpu_core_limit(const string& command, int cpu_core_limit)
{
  const int effective_cpu_core_limit = get_effective_cpu_core_limit(cpu_core_limit);
  if (effective_cpu_core_limit <= 0)
    return command;

  const string taskset = Glib::find_program_in_path("taskset");
  if (taskset.empty())
    throw std::runtime_error(
        "CPU limiting is enabled, but the 'taskset' command is unavailable. Install the util-linux package or disable the CPU core limit.");

  const string cpu_list = format_cpu_list(get_allowed_cpu_ids(), effective_cpu_core_limit);
  return shell_quote(taskset) + " --cpu-list " + shell_quote(cpu_list) + " " + command;
}

/**
 * \brief Human-readable executable/backend description for the bottle details tooltip.
 */
string Helper::get_runner_entrypoint_description(bool prefer_wine64, const string& wine_bin_path, std::optional<BottleTypes::Bit> bit)
{
  if (const std::optional<string> proton_root = find_geproton_root(wine_bin_path))
    return "Managed GE-Proton compatibility environment (" + proton_root.value() + ")";
  try
  {
    return resolve_wine(prefer_wine64, wine_bin_path, bit).loader;
  }
  catch (const std::runtime_error& error)
  {
    return error.what();
  }
}

/**
 * \brief Get the Winetricks binary location
 * \return the full path to Winetricks
 */
string Helper::get_winetricks_location()
{
  string path = "";
  if (file_exists(WinetricksExecutable))
  {
    path = WinetricksExecutable;
  }
  else
  {
    std::cout << "INFO: Could not find winetricks executable (will be downloaded)." << std::endl;
  }
  return path;
}

/**
 * \brief Get Wine version from CLI
 * \param[in] wine_64_bit If true use Wine 64-bit binary, false use 32-bit binary
 * \param[in] prefix_path Bottle prefix used to select the system loader
 * \param[in] wine_bin_path The path to the Wine binary directory
 * \param[in,out] cache Optional successful probes for this enumeration only
 * \throws runtime_error we could not determine Wine version
 * \return Return the wine version
 */
string Helper::get_wine_version(bool wine_64_bit, const string& prefix_path, const string& wine_bin_path, WineVersionCache* cache)
{
  if (const std::optional<string> proton_root = find_geproton_root(wine_bin_path))
  {
    string version = Glib::path_get_basename(proton_root.value());
    if (version.starts_with("GE-Proton"))
      version.erase(0, string("GE-Proton").size());
    return version;
  }
  const auto wine = resolve_wine(wine_64_bit, wine_bin_path, system_bitness(prefix_path, wine_bin_path));
  if (cache)
  {
    if (auto it = cache->find({wine.loader, wine.server}); it != cache->end())
      return it->second;
  }
  const auto& [exit_code, output] = exec(runner_environment(wine) + shell_quote(wine.loader) + " --version 2>&1");
  if (exit_code == 0 && !output.empty())
  {
    vector<string> results = split(output, '-');
    if (results.size() >= 2)
    {
      string result2 = results.at(1);
      vector<string> results2 = split(result2, ' ');
      if (results2.size() >= 1)
      {
        string version = results2.at(0); // just only get the version number (eg. 6.0)
        // Remove new lines
        version.erase(std::remove(version.begin(), version.end(), '\n'), version.end());
        if (cache && !version.empty())
          cache->emplace(std::make_pair(wine.loader, wine.server), version);
        return version;
      }
      else
      {
        std::cerr << "Error: Couldn't determine Wine version for machine: " << get_folder_name(prefix_path)
                  << ". Using wine executable: " << wine.loader << ", output: " << output << std::endl;
        throw std::runtime_error("Could not determine Wine version?\nSomething went wrong.");
      }
    }
    else
    {
      std::cerr << "Error: Couldn't determine Wine version for machine " << get_folder_name(prefix_path) << ". Using wine executable: " << wine.loader
                << ", output: " << output << std::endl;
      throw std::runtime_error("Could not determine Wine version?\nSomething went wrong.");
    }
  }
  else
  {
    std::cerr << "Error: Couldn't determine Wine version. No output." << std::endl;
    std::cerr << "Wine Binary path: " << wine_bin_path << std::endl;
    throw std::runtime_error("Could not determine Wine version for machine: " + get_folder_name(prefix_path) + ".\nUsing wine executable: '" +
                             wine.loader + "'.\n\nIs Wine installed correctly or did you provide the correct path for this machine?");
  }
}

/**
 * \brief Read data (file) from uri / url. If the contents is not too big.
 * Ignore errors (returns empty string).
 * \param uri URI/URL
 * \return data
 */
string Helper::open_file_from_uri(const string& uri)
{
  string contents;
  // Maybe also use: Glib::uri_unescape_string() ?
  auto file = Gio::File::create_for_uri(uri);
  try
  {
    gsize size = 0;
    auto stream = file->read();
    vector<uint8_t> buffer(stream->query_info()->get_size());
    stream->read_all(buffer.data(), buffer.size(), size);
    contents.assign(buffer.begin(), buffer.end());
  }
  catch (const Glib::Error& ex)
  {
    std::cerr << "Error: Could not open and/or read from URI. " << ex.what() << std::endl;
  }
  return contents;
}

/**
 * \brief Create new Wine bottle from prefix
 * \throw Throw an error when something went wrong during the creation of the bottle
 * \param[in] wine_64_bit If true use Wine 64-bit binary, false use 32-bit binary
 * \param[in] prefix_path The path to create a Wine bottle from
 * \param[in] bit Create 32-bit Wine of 64-bit Wine bottle
 * \param[in] disable_gecko_mono Do NOT install Mono & Gecko (by default should be false)
 * \throws runtime_error when we could not not create a new Wine bottle
 */
void Helper::create_wine_bottle(
    bool wine_64_bit, const string& prefix_path, BottleTypes::Bit bit, const bool disable_gecko_mono, const string& wine_bin_path)
{
  string wine_arch = "";
  switch (bit)
  {
  case BottleTypes::Bit::win32:
    wine_arch = " WINEARCH=win32";
    break;
  case BottleTypes::Bit::win64:
    wine_arch = " WINEARCH=win64";
    break;
  }
  string wine_dll_overrides = (disable_gecko_mono) ? " WINEDLLOVERRIDES=\"mscoree=d;mshtml=d\"" : "";
  const bool geproton = is_geproton_runner(wine_bin_path);
  if (geproton)
  {
    if (bit == BottleTypes::Bit::win32)
      throw std::runtime_error("GE-Proton supports only 64-bit WineGUI bottles. Use a regular Wine runner for a true 32-bit bottle.");
    require_umu_available();
  }
  const string runner_program =
      geproton ? build_runner_command(false, wine_bin_path, "\"\"") : build_runner_command(wine_64_bit, wine_bin_path, "wineboot", bit);
  string command = "WINEPREFIX=" + shell_quote(prefix_path) + wine_arch + wine_dll_overrides + " " + runner_program;
  const auto& [exit_code, output] = exec(command + " 2>&1");
  // UMU currently exits with status 1 for its intentional empty-command initialization after
  // Proton has successfully created the prefix. The resulting prefix is the authoritative signal.
  if (exit_code != 0 && !(geproton && bit == BottleTypes::Bit::win64 && is_wine_prefix_initialized(prefix_path)))
  {
    std::cerr << "Error: Couldn't create Wine bottle. Command: " << command << ", output: " << output << std::endl;
    throw std::runtime_error("Failed to create Wine prefix: " + get_folder_name(prefix_path) + ". \n\nWith the following output:\n\n" + output +
                             "\n\nCommand executed:\n" + command);
  }
}

// The confirmation can outlive the selected row. Bind deletion to both the
// saved UUID and the original directory entry, even if a copy retains that UUID.
std::function<void()> Helper::prepare_machine_removal(const MachineIdentity& target)
{
  namespace fs = std::filesystem;
  const fs::path path(target.prefix);
  if (!path.is_absolute() || !path.has_filename() || path.filename() == "." || path.filename() == ".." || target.prefix.contains('\0'))
    throw std::runtime_error("Invalid machine folder: " + target.prefix);

  auto verify = [original = PinnedMachine(target, PinnedMachine::Mode::Entry)]
  {
    if (!original.matches() || !is_wine_prefix_initialized(original.identity().prefix))
      throw std::runtime_error("WineGUI could not verify the original machine. Nothing was deleted. Refresh the machine list and try again.");
  };
  verify();
  return [path, verify]
  {
    verify();

    // Remove drive mappings as links, never their targets.
    std::error_code error;
    const auto removed = fs::remove_all(path, error);
    if (error)
      throw std::runtime_error("Could not remove " + path.string() + ": " + error.message());
    if (removed == 0)
      throw std::runtime_error("Machine folder no longer exists: " + path.string());
  };
}

/**
 * \brief Rename Wine bottle folder
 * \param[in] current_prefix_path Current wine bottle path
 * \param[in] new_prefix_path New wine bottle path
 * \throws runtime_error when we could not rename the Wine Bottle
 */
void Helper::rename_wine_bottle_folder(const string& current_prefix_path, const string& new_prefix_path)
{
  // A rename must never nest a prefix in, or replace, another machine.
  if (!Helper::dir_exists(current_prefix_path))
    throw std::runtime_error("Machine folder not found: " + current_prefix_path);
  if (renameat2(AT_FDCWD, current_prefix_path.c_str(), AT_FDCWD, new_prefix_path.c_str(), RENAME_NOREPLACE) != 0)
  {
    const int error = errno;
    if (error == EEXIST)
      throw std::runtime_error("This folder already exists. Choose another folder name.");
    throw std::runtime_error("Could not rename the machine folder: " + string(std::strerror(error)));
  }
}

// Reserve the final path before Wine or the copier can write to it. Only a
// successful initialization transfers ownership of this directory to the user.
void Helper::initialize_machine_folder(const string& path,
                                       const std::function<void()>& initialize,
                                       const std::optional<string>& wine_bin_path,
                                       std::optional<BottleTypes::Bit> creation_bit)
{
  if (mkdir(path.c_str(), 0700) != 0)
  {
    const int error = errno;
    if (error == EEXIST)
      throw std::runtime_error("This folder already exists. Choose another folder name.");
    throw std::runtime_error("Could not create the machine folder: " + string(std::strerror(error)));
  }

  // Keep the inode open so it cannot be reused if the directory is replaced.
  auto close_dir = [](DIR* dir) { closedir(dir); };
  std::unique_ptr<DIR, decltype(close_dir)> folder(opendir(path.c_str()), close_dir);
  struct stat created{};
  if (!folder || fstat(dirfd(folder.get()), &created) != 0)
    throw std::runtime_error("Could not verify the new machine folder: " + path);

  try
  {
    initialize();
  }
  catch (const std::exception& failure)
  {
    const string reason = failure.what();
    // Only creation starts Wine. Clones have no server to wait for.
    if (wine_bin_path)
    {
      const auto result = wait_until_wineserver_is_terminated(path, *wine_bin_path, WineServerTimeout, creation_bit);
      if (result == WineServerWaitResult::TimedOut || (result == WineServerWaitResult::LaunchFailed && has_running_wine_application(path, true)))
        throw std::runtime_error(reason + "\nWine is still running. The incomplete folder was kept at " + path);
    }

    struct stat current{};
    if (lstat(path.c_str(), &current) != 0 || current.st_dev != created.st_dev || current.st_ino != created.st_ino)
      throw std::runtime_error(reason + "\nThe machine folder changed during setup. Check " + path);

    std::error_code error;
    std::filesystem::remove_all(path, error);
    if (error)
      throw std::runtime_error(reason + "\nCould not remove the incomplete folder " + path + ": " + error.message());
    throw;
  }
}

void Helper::copy_wine_bottle_folder(const string& source_prefix_path,
                                     const string& destination_prefix_path,
                                     const std::function<void()>& finish_copy)
{
  namespace fs = std::filesystem;
  if (!fs::is_directory(source_prefix_path))
    throw std::runtime_error("Machine folder not found: " + source_prefix_path);

  // Resolve the root and storage directory, including aliases, before creating
  // anything. A copy inside the source would recursively copy itself.
  const auto source = fs::canonical(source_prefix_path);
  auto parent = fs::canonical(fs::absolute(destination_prefix_path).parent_path());
  while (true)
  {
    if (fs::equivalent(parent, source))
      throw std::runtime_error("Choose a destination outside the original machine folder.");
    if (parent == parent.root_path())
      break;
    parent = parent.parent_path();
  }

  initialize_machine_folder(destination_prefix_path,
                            [&]
                            {
                              // Preserve dosdevices links without traversing the host drives they point to.
                              fs::copy(source, destination_prefix_path, fs::copy_options::recursive | fs::copy_options::copy_symlinks);
                              if (finish_copy)
                                finish_copy();
                            });
}

static bool rebase_command(string& command, const string& old_prefix, const string& new_prefix)
{
  if (old_prefix.empty() || old_prefix == new_prefix || !command.starts_with(old_prefix) ||
      (command.size() > old_prefix.size() && command[old_prefix.size()] != '/'))
    return false;
  command.replace(0, old_prefix.size(), new_prefix);
  return true;
}

bool Helper::rebase_application_commands(std::map<int, ApplicationData>& apps, const string& old_prefix, const string& new_prefix)
{
  bool changed = false;
  for (auto& [_, app] : apps)
    if (rebase_command(app.command, old_prefix, new_prefix))
      changed = true;
  return changed;
}

/**
 * \brief Get Wine bottle folder name
 * \param[in] prefix_path Bottle prefix
 * \return Folder name
 */
string Helper::get_folder_name(const string& prefix_path)
{
  // Retrieve bottle folder from the directory path
  return get_bottle_dir_from_prefix(prefix_path);
}

/**
 * \brief Get system processor bit (32/64). *Throw runtime_error* when not found.
 * \param[in] prefix_path Bottle prefix
 * \throws runtime_error when Windows registry could not be opened or could not determine Windows version
 * \return 32-bit or 64-bit
 */
BottleTypes::Bit Helper::get_windows_bitness(const string& prefix_path)
{
  // Wine records the prefix architecture in the registry header. Stop before
  // the first key so values in the registry cannot masquerade as metadata.
  for (const auto& registry : {SystemReg, UserReg})
  {
    std::ifstream input(Glib::build_filename(prefix_path, registry));
    string line;
    while (std::getline(input, line))
    {
      if (line.ends_with('\r'))
        line.pop_back();
      if (line.starts_with("["))
        break;
      if (!line.starts_with("#arch="))
        continue;
      if (line == "#arch=win32")
        return BottleTypes::Bit::win32;
      if (line == "#arch=win64")
        return BottleTypes::Bit::win64;
      throw std::runtime_error("Invalid Wine architecture in " + registry + " for machine: " + prefix_path);
    }
  }
  throw std::runtime_error("Could not determine Windows system bit for Wine machine: " + prefix_path);
}

/**
 * \brief Check whether Wine or Proton created the minimum expected prefix structure.
 */
bool Helper::is_wine_prefix_initialized(const string& prefix_path)
{
  const std::filesystem::path prefix(prefix_path);
  std::error_code error_code;
  return std::filesystem::is_regular_file(prefix / "system.reg", error_code) && std::filesystem::is_regular_file(prefix / "user.reg", error_code) &&
         std::filesystem::is_directory(prefix / "drive_c" / "windows", error_code);
}

/**
 * \brief Get Audio driver
 * \param[in] prefix_path Bottle prefix
 * \throws runtime_error when Windows registry could not be opened
 * \return Audio Driver (eg. alsa/coreaudio/oss/pulse)
 */
BottleTypes::AudioDriver Helper::get_audio_driver(const string& prefix_path)
{
  string file_path = Glib::build_filename(prefix_path, UserReg);
  string value = Helper::get_reg_value(file_path, RegKeyAudio, RegNameAudio);
  if (!value.empty())
  {
    if (value.compare("pulse") == 0)
    {
      return BottleTypes::AudioDriver::pulseaudio;
    }
    else if (value.compare("alsa") == 0)
    {
      return BottleTypes::AudioDriver::alsa;
    }
    else if (value.compare("oss") == 0)
    {
      return BottleTypes::AudioDriver::oss;
    }
    else if (value.compare("coreaudio") == 0)
    {
      return BottleTypes::AudioDriver::coreaudio;
    }
    else if (value.compare("disabled") == 0)
    {
      return BottleTypes::AudioDriver::disabled;
    }
    else
    {
      // Otherwise just return PulseAudio
      return BottleTypes::AudioDriver::pulseaudio;
    }
  }
  else
  {
    // If not found, it is set to PulseAudio
    return BottleTypes::AudioDriver::pulseaudio;
  }
}

/**
 * \brief Get emulation resolution
 * \param[in] prefix_path Bottle prefix
 * \throws runtime_error when Windows registry could not be opened
 * \return Return the virtual desktop resolution or empty string when disabled fully.
 */
string Helper::get_virtual_desktop(const string& prefix_path)
{
  string file_path = Glib::build_filename(prefix_path, UserReg);
  // Check if emulate desktop is enabled. Eg. "Desktop"="Default"
  string emulate_desktop_value = Helper::get_reg_value(file_path, RegKeyVirtualDesktop, RegNameVirtualDesktop);
  string resolution;
  if (!emulate_desktop_value.empty())
  {
    // The resolution can be found in Key: Software\\Wine\\Explorer\\Desktops with the Value name set as value
    // (see above, "Default" is the default value). eg. "Default"="1024x768"
    string resolution_value = Helper::get_reg_value(file_path, RegKeyVirtualDesktopResolution, RegNameVirtualDesktopDefault);
    if (!resolution_value.empty())
    {
      resolution = resolution_value;
    }
  }
  return resolution;
}

/**
 * \brief Get the date/time of the last time the Wine Inf file was updated
 * \param[in] prefix_path Bottle prefix
 * \throws runtime_error when we could not determine last wine update timestamp
 * \return Date/time of last update
 */
string Helper::get_last_wine_updated(const string& prefix_path)
{
  string file_path = Glib::build_filename(prefix_path, UpdateTimestamp);
  if (Helper::file_exists(file_path))
  {
    string epoch_time = read_file(file_path);
    epoch_time.erase(std::remove(epoch_time.begin(), epoch_time.end(), '\n'), epoch_time.end());
    if (!epoch_time.empty())
    {
      time_t secsSinceEpoch = strtoul(epoch_time.c_str(), NULL, 0);
      std::stringstream stringStream;
      stringStream << std::put_time(localtime(&secsSinceEpoch), "%Y-%m-%d %H:%M");
      return stringStream.str();
    }
    else
    {
      std::cerr << "Error: Couldn't determine last Wine update timestamp. Prefix path: " << prefix_path << ", file path: " << file_path << std::endl;
      throw std::runtime_error("Could not determine last time Wine update timestamp, for Wine machine: " + get_folder_name(prefix_path) +
                               "\n\nFull location: " + prefix_path);
    }
  }
  else
  {
    std::cerr << "Error: Couldn't determine last Wine update timestamp, file doesn't exists. Prefix path: " << prefix_path
              << ", file path: " << file_path << std::endl;
    throw std::runtime_error("Could not determine last time wine update timestamp, for Wine machine: " + get_folder_name(prefix_path) +
                             "\n\nFull location: " + prefix_path);
  }
}

/**
 * \brief Get Bottle status and Windows version.
 * Hint: use wait_until_wineserver_is_terminated, if you want to wait until the Bottle is fully created
 * \param[in] prefix_path Bottle prefix
 * \return tuple of (bool, BottleTypes::Windows, string). Bool indicates if bottle is valid, BottleTypes::Windows indicates Windows version,
 * and string contains error message when bool is false.
 */
std::tuple<bool, BottleTypes::Windows, std::string> Helper::get_bottle_status_and_windows_version(const string& prefix_path)
{
  // Check if some directories exists, and system registry file,
  // and finally, if we can read-out the Windows OS version without errors
  if (Helper::dir_exists(prefix_path) && Helper::dir_exists(Glib::build_filename(prefix_path, "dosdevices")) &&
      Helper::file_exists(Glib::build_filename(prefix_path, SystemReg)))
  {
    try
    {
      BottleTypes::Windows windows = Helper::get_windows_version(prefix_path);
      return std::make_tuple(true, windows, "");
    }
    catch (const std::runtime_error& error)
    {
      return std::make_tuple(false, BottleTypes::Windows::Unknown, error.what());
    }
  }
  else
  {
    return std::make_tuple(false, BottleTypes::Windows::Unknown, "Required files/directories are missing in the Wine bottle.");
  }
}

/**
 * \brief Retrieve the Linux icon path and comment from Linux .desktop file using the Windows shortcut path (.lnk file).
 * Searching for the desktop file at: ~/.local/share/applications/wine. And then search for the icon image at: ~/.local/share/icons.
 * \param[in] shortcut_path Path of Windows shortcut (*.lnk file)
 * \throws runtime_error when we could not find the file extension or application menu item. Or Glib::FileError when desktop file could not be opened.
 * \return Icon path under Linux + Comment tuple (in both cases an empty string is possible)
 */
std::tuple<string, string> Helper::get_menu_program_icon_path_and_comment(const string& shortcut_path)
{
  string icon;
  string comment;
  int strip_length = RegValueMenu.length();
  std::size_t pos = shortcut_path.find(RegValueMenu);
  if (pos != std::string::npos)
  {
    string path = shortcut_path.substr(pos + strip_length); // Strip the path until "\Start Menu\"
    // Convert backslash to single forward slash (for Unix style)
    std::replace(path.begin(), path.end(), '\\', '/');

    string home_dir = Glib::get_home_dir();
    // Add prefix to path
    path = home_dir + "/.local/share/applications/wine/" + path;
    // Change .lnk to .desktop extension
    std::size_t dot_pos = path.find_last_of(".");
    if (dot_pos != std::string::npos)
    {
      path.replace(dot_pos + 1, std::string::npos, "desktop");
      // Read desktop file from disk
      string file_content = Helper::read_file(path);
      // Get icon
      std::size_t icon_pos = file_content.find("Icon=");
      if (icon_pos != std::string::npos)
      {
        string icon_content = file_content.substr(icon_pos + 5); // 5 is the length of 'Icon='
        icon_content.resize(icon_content.find_first_of('\n'));
        //  Use the 32x32 png image
        icon = home_dir + "/.local/share/icons/hicolor/32x32/apps/" + icon_content + ".png";
      }
      // Get comment
      std::size_t comment_pos = file_content.find("Comment=");
      if (comment_pos != std::string::npos)
      {
        string comment_content = file_content.substr(comment_pos + 8); // 8 is the length of 'Comment='
        comment_content.resize(comment_content.find_first_of('\n'));
        comment = comment_content;
      }
    }
    else
    {
      throw std::runtime_error("Could not find extension in application menu item: " + shortcut_path);
    }
  }
  else
  {
    throw std::runtime_error("Application menu item is not part of the start menu: " + shortcut_path);
  }
  return std::make_tuple(icon, comment);
}

/**
 * \brief Retrieve the Linux app icon path from desktop file under Linux.
 * Trying to find the same desktop file under Linux, using the syntax: <prefix_path>/drive_c/<desktop_file_path>. And then search for the icon in:
 * ~/.local/share/icons.
 * \param[in] prefix_path Bottle prefix
 * \param[in] desktop_file_path Path of the desktop file under Windows
 * \throws Glib::FileError when desktop file could not be opened
 * \return Icon path under Linux (empty string is possible)
 */
string Helper::get_desktop_program_icon_path(const string& prefix_path, const string& desktop_file_path)
{
  string icon;
  string desktop_path = desktop_file_path.substr(3); // Strip C:\ prefix
  // Convert backslash to single forward slash (for Unix style)
  std::replace(desktop_path.begin(), desktop_path.end(), '\\', '/');
  // Add prefix and /drive_c/ folder to path
  desktop_path = prefix_path + "/drive_c/" + desktop_path;
  // Read desktop file from disk
  string file_content = Helper::read_file(desktop_path);
  // Get icon
  std::size_t icon_pos = file_content.find("Icon=");
  if (icon_pos != std::string::npos)
  {
    file_content = file_content.substr(icon_pos + 5);
    file_content.resize(file_content.find_first_of('\n'));
    // Use the 32x32 png image
    icon = Glib::get_home_dir() + "/.local/share/icons/hicolor/32x32/apps/" + file_content + ".png";
  }
  return icon;
}

/**
 * \brief Retrieve target path from Windows shortcut (*.lnk) file.
 * Which could be used to guess the icon based on the file extension.
 * (in the future we might also read the comment from the lnk file)
 * \param[in] prefix_path Bottle prefix
 * \param[in] shortcut_path Windows shortcut file path
 * \throws runtime_error when target path could not be found or Glib::FileError when Windows shortcut file could not be opened
 * \return Icon path
 */
string Helper::get_program_icon_from_shortcut_file(const string& prefix_path, const string& shortcut_path)
{
  string target_path;
  string shortcut_path_linux = shortcut_path.substr(3); // Strip C:\ prefix
  // Convert backslash to single forward slash (for Unix style)
  std::replace(shortcut_path_linux.begin(), shortcut_path_linux.end(), '\\', '/');
  // Add prefix and /drive_c/ folder to path
  shortcut_path_linux = prefix_path + "/drive_c/" + shortcut_path_linux;
  // Read Shortcut file from disk
  string file_content = Helper::read_file(shortcut_path_linux);
  // Convert content to hex value string
  string hex_content = Helper::string2hex(file_content);
  std::size_t target_path_starts = hex_content.find("431000000000"); // Searching for x43x10x00x00x00x00 hex pattern (C:\ drive)
  if (target_path_starts == std::string::npos)
  {
    // Fallback, try to search on D:\ drive
    target_path_starts = hex_content.find("441000000000");
  }
  if (target_path_starts == std::string::npos)
  {
    // Fallback, try to search on Z:\ drive
    target_path_starts = hex_content.find("5A1000000000");
  }
  if (target_path_starts != std::string::npos)
  {
    hex_content = hex_content.substr(target_path_starts + 12); // Remove all content incl. hex search string
    hex_content.resize(hex_content.find("00"));                // Until the first x00 hex value
    // Convert hex string back to normal string
    target_path = Helper::hex2string(hex_content);
  }
  if (!target_path.empty())
  {
    return string_to_icon(target_path);
  }
  else
  {
    throw std::runtime_error("No target path found in Windows shortcut: " + shortcut_path);
  }
}

/**
 * \brief Get C:\ Drive location
 * \param[in] prefix_path Bottle prefix
 * \throws runtime_error when we could not determine C:\ drive location
 * \return Location of C:\ location under unix
 */
string Helper::get_c_letter_drive(const string& prefix_path)
{
  // Determ C location
  string c_drive_location = Glib::build_filename(prefix_path, "dosdevices", "c:");
  if (Helper::dir_exists(prefix_path) && Helper::dir_exists(c_drive_location))
  {
    return c_drive_location;
  }
  else
  {
    throw std::runtime_error("Could not determine C:\\ drive location, for Wine machine: " + get_folder_name(prefix_path) +
                             "\n\nFull location: " + prefix_path);
  }
}

/**
 * \brief Check if *directory* exists or not
 * \param[in] dir_path The directory to be checked for existence
 * \return true if exists, otherwise false
 */
bool Helper::dir_exists(const string& dir_path)
{
  return Glib::file_test(dir_path, Glib::FileTest::IS_DIR);
}

/**
 * \brief Create directory (with parent directories if needed)
 * \param[in] dir_path The directory to be created
 * \return true if successfully created, otherwise false
 */
bool Helper::create_dir(const string& dir_path)
{
  Glib::RefPtr<Gio::File> directory = Gio::File::create_for_path(dir_path);
  if (directory)
    return directory->make_directory_with_parents();
  else
    return false;
}

/**
 * \brief Check if regular file exists or not. True if exists.
 * \param[in] file_path The file to be checked for existence
 * \return true if exists, otherwise false
 */
bool Helper::file_exists(const string& file_path)
{
  return Glib::file_test(file_path, Glib::FileTest::IS_REGULAR);
}

/**
 * \brief Install or update Winetricks (eg. when not found locally yet)
 * Throws an error if the download and/or install was not successful.
 * \throws runtime_error when we have incorrect file permissions or the winetrick script could not be found
 */
void Helper::install_or_update_winetricks()
{
  // Check if ~/.local/share/winegui directory is created
  if (!dir_exists(WineGuiDataDir))
  {
    bool created = create_dir(WineGuiDataDir);
    if (!created)
    {
      std::cerr << "Error: Couldn't create the WineGUI data folder. Data path: " << WineGuiDataDir << std::endl;
      throw std::runtime_error("Incorrect permissions to create a WineGUI data folder (" + WineGuiDataDir + ")! Abort.");
    }
  }

  const auto& [exit_code, output] =
      exec("cd \"$(mktemp -d)\" && wget -q https://raw.githubusercontent.com/Winetricks/winetricks/master/src/winetricks "
           "&& chmod +x winetricks && mv winetricks " +
           WinetricksExecutable + " 2>&1");
  if (exit_code != 0)
  {
    std::cerr << "Error: Downloading Winetricks failed. Winetricks path: " << WinetricksExecutable << std::endl;
    std::cerr << "Error: " << output << std::endl;
    throw std::runtime_error("Winetricks helper script can not be downloaded. This could/will result into issues with WineGUI!");
  }

  // Winetricks script should exists now...
  if (!file_exists(WinetricksExecutable))
  {
    std::cerr << "Error: Couldn't find Winetricks script. Winetricks path: " << WinetricksExecutable << std::endl;
    throw std::runtime_error("Winetricks helper script can not be found / installed. This could/will result into issues with WineGUI!");
  }
}

/**
 * \brief Update an existing local Winetricks, only useful if winetricks is already deployed.
 * \throws invalid_argument when we could not update the winetrick script
 * \throws runtime_error when we could not update the winetrick script
 */
void Helper::self_update_winetricks()
{
  if (file_exists(WinetricksExecutable))
  {
    const auto& [exit_code, output] = exec(WinetricksExecutable + " --self-update 2>&1");
    if (exit_code != 0)
    {
      // TODO: This could be a bug as well, maybe fallback to redownloading the winetricks binary?
      // Because the --self-update flag should be always present (ps. avoid a dead-loop).
      std::cerr << "Error: Couldn't update Winetricks script. Winetricks path: " << WinetricksExecutable << ", output: " << output << std::endl;
      throw std::invalid_argument("Could not update Winetricks, keep using the version " + Helper::get_winetricks_version());
    }
  }
  else
  {
    std::cerr << "Error: Couldn't update Winetricks script. Winetricks doesn't exists. Winetricks path: " << WinetricksExecutable << std::endl;
    throw std::runtime_error("Try to update the Winetricks script, while there is no winetricks installed/not found!");
  }
}

namespace
{
  std::pair<int, string> run_bottle_configuration(const string& prefix_path,
                                                  bool prefer_wine64,
                                                  const string& wine_bin_path,
                                                  const string& command,
                                                  std::optional<BottleTypes::Bit> creation_bit = std::nullopt)
  {
    int exit_code = 0;
    vector<pair<string, string>> environment;
    if (creation_bit && wine_bin_path.empty())
      environment.emplace_back("WINEARCH", *creation_bit == BottleTypes::Bit::win32 ? "win32" : "win64");
    string output = Helper::run_program_under_wine(prefer_wine64, prefix_path, 1, command, "", environment, false, true, wine_bin_path, &exit_code, 0,
                                                   creation_bit);
    return {exit_code, output};
  }
}

/**
 * \brief Set Windows OS version by using Winetricks
 * \param[in] prefix_path Bottle prefix
 * \param[in] windows Windows version (enum)
 * \throws runtime_error when we could not set the Windows OS version
 */
void Helper::set_windows_version(const string& prefix_path,
                                 BottleTypes::Windows windows,
                                 bool prefer_wine64,
                                 const string& wine_bin_path,
                                 std::optional<BottleTypes::Bit> creation_bit)
{
  if (file_exists(WinetricksExecutable) || is_geproton_runner(wine_bin_path))
  {
    string win = BottleTypes::get_winetricks_string(windows);
    const auto& [exit_code, output] = run_bottle_configuration(prefix_path, prefer_wine64, wine_bin_path, "winetricks " + win, creation_bit);
    if (exit_code != 0)
    {
      std::cerr << "Error: Couldn't set Windows OS version. Wine prefix path: " << prefix_path << ", Winetricks path: " << WinetricksExecutable
                << ", to Windows version: " << BottleTypes::to_string(windows) << "(Winetricks string: " << win << ")"
                << ", output: " << output << std::endl;
      throw std::runtime_error("Could not set Windows OS version");
    }
  }
  else
  {
    std::cerr << "Error: Couldn't set Windows OS version, no Winetricks executable found. Winetricks path: " << WinetricksExecutable << std::endl;
  }
  if (!file_exists(WinetricksExecutable) && !is_geproton_runner(wine_bin_path))
    throw std::runtime_error("Could not configure this bottle: Winetricks is missing.");
  // Registry files just changed on disk, drop any cached copy for this bottle
  invalidate_reg_cache(prefix_path);
}

/**
 * \brief Set custom virtual desktop resolution by using Winetricks
 * \param[in] prefix_path Bottle prefix
 * \param[in] resolution New screen resolution (eg. 1920x1080)
 * \throws runtime_error when we could not set the virtual desktop resolution
 */
void Helper::set_virtual_desktop(
    const string& prefix_path, string resolution, bool prefer_wine64, const string& wine_bin_path, std::optional<BottleTypes::Bit> creation_bit)
{
  if (file_exists(WinetricksExecutable) || is_geproton_runner(wine_bin_path))
  {
    vector<string> res = split(resolution, 'x');
    if (res.size() >= 2)
    {
      int x = 0, y = 0;
      try
      {
        x = std::atoi(res.at(0).c_str());
        y = std::atoi(res.at(1).c_str());
      }
      catch (std::exception const& e)
      {
        std::cerr << "Error: Couldn't set virtual desktop resolution, Winetricks path: " << WinetricksExecutable << ", error message: " << e.what()
                  << std::endl;
        throw std::runtime_error("Could not set virtual desktop resolution (invalid input)");
      }

      if (x < 640 || y < 480)
      {
        // Set to minimum resolution
        resolution = "640x480";
      }

      const auto [exit_code, output] =
          run_bottle_configuration(prefix_path, prefer_wine64, wine_bin_path, "winetricks vd=" + resolution, creation_bit);
      if (exit_code != 0)
      {
        std::cerr << "Error: Couldn't set virtual desktop resolution. Wine prefix path: " << prefix_path
                  << ", Winetricks path: " << WinetricksExecutable << ", output: " << output << std::endl;
        throw std::runtime_error("Could not set virtual desktop resolution");
      }
    }
    else
    {
      std::cerr << "Error: Couldn't set virtual desktop resolution, invalid input. Wine prefix path: " << prefix_path
                << ", Winetricks path: " << WinetricksExecutable << std::endl;
      throw std::runtime_error("Could not set virtual desktop resolution (invalid input)");
    }
  }
  else
  {
    std::cerr << "Error:Couldn't set virtual desktop resolution, no Winetricks executable found. Wine prefix path: " << prefix_path
              << ", Winetricks path: " << WinetricksExecutable << std::endl;
  }
  if (!file_exists(WinetricksExecutable) && !is_geproton_runner(wine_bin_path))
    throw std::runtime_error("Could not configure this bottle: Winetricks is missing.");
  // Registry files just changed on disk, drop any cached copy for this bottle
  invalidate_reg_cache(prefix_path);
}

/**
 * \brief Disable Virtual Desktop fully by using Winetricks
 * \param[in] prefix_path Bottle prefix
 * \throws runtime_error when we could not disable the virtual desktop
 */
void Helper::disable_virtual_desktop(const string& prefix_path, bool prefer_wine64, const string& wine_bin_path)
{
  if (file_exists(WinetricksExecutable) || is_geproton_runner(wine_bin_path))
  {
    const auto& [exit_code, output] = run_bottle_configuration(prefix_path, prefer_wine64, wine_bin_path, "winetricks vd=off");
    if (exit_code != 0)
    {
      std::cerr << "Error: Couldn't disable desktop, Winetricks path: " << WinetricksExecutable << ", output: " << output << std::endl;
      throw std::runtime_error("Could not disable virtual desktop");
    }
  }
  else
  {
    std::cerr << "Error:Couldn't disable desktop, no Winetricks executable found. Winetricks path: " << WinetricksExecutable << std::endl;
  }
  if (!file_exists(WinetricksExecutable) && !is_geproton_runner(wine_bin_path))
    throw std::runtime_error("Could not configure this bottle: Winetricks is missing.");
  // Registry files just changed on disk, drop any cached copy for this bottle
  invalidate_reg_cache(prefix_path);
}

/**
 * \brief Set Audio Driver by using Winetricks
 * \param[in] prefix_path Bottle prefix
 * \param[in] audio_driver Audio driver to be set
 * \throws runtime_error when we could not set the auditor driver
 */
void Helper::set_audio_driver(const string& prefix_path,
                              BottleTypes::AudioDriver audio_driver,
                              bool prefer_wine64,
                              const string& wine_bin_path,
                              std::optional<BottleTypes::Bit> creation_bit)
{
  if (file_exists(WinetricksExecutable) || is_geproton_runner(wine_bin_path))
  {
    string audio = BottleTypes::get_winetricks_string(audio_driver);
    const auto& [exit_code, output] = run_bottle_configuration(prefix_path, prefer_wine64, wine_bin_path, "winetricks sound=" + audio, creation_bit);
    if (exit_code != 0)
    {
      std::cerr << "Error: Couldn't set audio driver. Wine prefix path: " << prefix_path << ", Winetricks path: " << WinetricksExecutable
                << ", to audio driver: " << BottleTypes::to_string(audio_driver) << "(Winetricks string: " << audio << ")"
                << ", output: " << output << std::endl;
      throw std::runtime_error("Could not set Audio driver");
    }
  }
  else
  {
    std::cerr << "Error:Couldn't set audio driver, no Winetricks executable found. Wine prefix path: " << prefix_path
              << ", Winetricks path: " << WinetricksExecutable << std::endl;
  }
  if (!file_exists(WinetricksExecutable) && !is_geproton_runner(wine_bin_path))
    throw std::runtime_error("Could not configure this bottle: Winetricks is missing.");
  // Registry files just changed on disk, drop any cached copy for this bottle
  invalidate_reg_cache(prefix_path);
}

/**
 * \brief Get menu items/links from Wine bottle
 * \param prefix_path Bottle prefix
 * \throws runtime_error when Windows registry could not be opened
 * \return array of menu items/links (value data only)
 */
vector<string> Helper::get_menu_items(const string& prefix_path)
{
  string file_path = Glib::build_filename(prefix_path, UserReg);
  // Key menu items from registry, only get the data keys containing "\\Start Menu\\" and ignore key values containing "applications-merged"
  return Helper::get_reg_keys_value_data_filter_ignore(file_path, RegKeyMenuFiles, RegValueMenu, "applications-merged");
}

/**
 * \brief Get desktop items/links from Wine bottle
 * \param prefix_path Bottle prefix
 * \throws runtime_error when Windows registry could not be opened
 * \return array of pairs of desktop items (value name + value data)
 */
vector<pair<string, string>> Helper::get_desktop_items(const string& prefix_path)
{
  string file_path = Glib::build_filename(prefix_path, UserReg);
  // Key desktop items from registry, only get the data keys containing "\\Desktop\\"
  return Helper::get_reg_keys_name_data_pair_filter(file_path, RegKeyMenuFiles, RegValueDesktop);
}

/**
 * \brief Retrieve WINEDEBUG string from debug log level
 * \param[in] log_level Log level
 * \return Wine Debug string (can be used in WINEDEBUG)
 */
string Helper::log_level_to_winedebug_string(int log_level)
{
  switch (log_level)
  {
  case 0: // Off
    return "-all";
  case 1:      // Default
    return ""; // Do nothing (default)
  case 2:      // Only errors
    return "fixme-all";
  case 3: // Warning + all (recommended for debugging)
    return "warn+all";
  case 4: // Log frames per second
    return "+fps";
  case 5: // Disable D3D messages / checking for GL errors
    return "-d3d";
  case 6: // Relay + Heap
    return "+relay,+heap";
  case 7: // Relay + message box
    return "+relay,+msgbox";
  case 8: // All except relay
    return "+all,-relay";
  case 9: // Log all
    return "+all";
  default:
    return "- Unknown Log Level -";
  }
}

/**
 * \brief Get a Wine GUID based on the application name (if installed)
 * \param[in] wine_64_bit If true use Wine 64-bit binary, false use 32-bit binary
 * \param[in] prefix_path Bottle prefix
 * \param[in] application_name Application name to search for
 * \return GUID or empty string when not installed/found
 */
string Helper::get_wine_guid(bool wine_64_bit, const string& prefix_path, const string& application_name, const string& wine_bin_path)
{
  int exit_code = 0;
  string output = run_program_under_wine(wine_64_bit, prefix_path, 1, "uninstaller --list", "", {}, false, true, wine_bin_path, &exit_code);
  if (exit_code == 0)
  {
    for (const string& line : split(output, '\n'))
    {
      if (!line.contains(application_name))
        continue;
      const auto guid_start = line.find('{');
      const auto guid_end = line.find('}', guid_start);
      if (guid_start != string::npos && guid_end != string::npos)
        return line.substr(guid_start + 1, guid_end - guid_start - 1);
    }
  }
  return "";
}

/**
 * \brief Check DLL can be found in overrides and set to a specific load order
 * \param[in] prefix_path Bottle prefix
 * \param[in] dll_name DLL Name
 * \param[in] load_order (Optional) DLL load order enum value (Default 'native')
 * \throws runtime_error when Windows registry could not be opened
 * \return True if specified load order matches the DLL overrides registry value
 */
bool Helper::get_dll_override(const string& prefix_path, const string& dll_name, DLLOverride::LoadOrder load_order)
{
  string file_path = Glib::build_filename(prefix_path, UserReg);
  string value_name = dll_name;
  string value = Helper::get_reg_value(file_path, RegKeyDllOverrides, value_name);
  return DLLOverride::to_string(load_order) == value;
}

/**
 * \brief Retrieve the uninstaller from GUID (if available)
 * \param[in] prefix_path Bottle prefix
 * \param[in] uninstallerKey GUID or application name of the uninstaller (can also be found by running: wine
 * uninstaller --list)
 * \throws runtime_error when Windows registry could not be opened
 * \return Uninstaller display name or empty string if not found
 */
string Helper::get_uninstaller(const string& prefix_path, const string& uninstallerKey)
{
  string file_path = Glib::build_filename(prefix_path, SystemReg);
  string key_name = "[Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Uninstall\\\\" + uninstallerKey;
  return Helper::get_reg_value(file_path, key_name, "DisplayName");
}

/**
 * \brief Check if any uninstaller entry has a display name starting with the given prefix.
 * Scans all uninstaller subkeys, so no version-specific product GUIDs are needed
 * (unlike get_uninstaller(), which breaks whenever the package build - and thus its GUID - changes).
 * \param[in] prefix_path Bottle prefix
 * \param[in] display_name_prefix The display name prefix to match (eg. "Microsoft Visual C++ 2010")
 * \throws runtime_error when Windows registry could not be opened
 * \return True when an uninstaller display name matches the prefix, otherwise false
 */
bool Helper::has_uninstaller_display_name_prefix(const string& prefix_path, const string& display_name_prefix)
{
  static const string uninstall_key_prefix = "[Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Uninstall\\\\";
  static const string display_name_pattern = "\"DisplayName\"=\"";
  string file_path = Glib::build_filename(prefix_path, SystemReg);
  auto lines = get_reg_file_lines(file_path);
  if (!lines)
  {
    std::cerr << "Error: Couldn't open registry file during has_uninstaller_display_name_prefix(). Trying to read from file: " << file_path
              << "(using display name prefix: " << display_name_prefix << ")" << std::endl;
    throw std::runtime_error("Could not open registry file!");
  }

  bool inside_uninstall_section = false;
  for (const string& line : *lines)
  {
    if (line.starts_with('['))
    {
      // New key section; check whether it's an uninstaller subkey
      inside_uninstall_section = line.starts_with(uninstall_key_prefix);
    }
    else if (inside_uninstall_section && line.starts_with(display_name_pattern))
    {
      if (line.compare(display_name_pattern.size(), display_name_prefix.size(), display_name_prefix) == 0)
        return true;
    }
  }
  return false;
}

/**
 * \brief Check whether a DLL file inside the bottle is a Wine builtin DLL (and thus not a native/Microsoft DLL).
 * Wine-built DLLs carry a "Wine builtin DLL" signature in the DOS stub of the PE header,
 * which is also how winecfg distinguishes builtin from native DLL files.
 * \param[in] dll_file_path Full path to the DLL file
 * \return True when the file exists and is a Wine builtin DLL, false when it's a native DLL (or the file doesn't exist)
 */
bool Helper::is_wine_builtin_dll(const string& dll_file_path)
{
  static const string wine_builtin_signature = "Wine builtin DLL";
  std::ifstream dll_file(dll_file_path, std::ios::binary);
  if (!dll_file.is_open())
    return false;
  // The signature is located within the DOS stub, so reading the first 128 bytes is sufficient
  char buffer[128] = {0};
  dll_file.read(buffer, sizeof(buffer));
  string header(buffer, static_cast<size_t>(dll_file.gcount()));
  return header.find(wine_builtin_signature) != string::npos;
}

/**
 * \brief Retrieve a font file_path from the system registry
 * \param[in] prefix_path Bottle prefix
 * \param[in] bit Bottle bit (32 or 64) enum
 * \param[in] fontName Font name
 * \throws runtime_error when Windows registry could not be opened
 * \return Font file_path (or empty string if not found)
 */
string Helper::get_font_filename(const string& prefix_path, BottleTypes::Bit bit, const string& fontName)
{
  string file_path = Glib::build_filename(prefix_path, SystemReg);
  string key_name = "";
  switch (bit)
  {
  case BottleTypes::Bit::win32:
    key_name = "[Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Fonts]";
    break;
  case BottleTypes::Bit::win64:
    key_name = "[Software\\\\Wow6432Node\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Fonts]";
    break;
  }
  return Helper::get_reg_value(file_path, key_name, fontName);
}

/**
 * \brief Get path to an image resource located in a global data directory (like /usr/share)
 * \param[in] filename Name of image
 * \return Path to the requested image (or empty string if not found)
 */
string Helper::get_image_location(const string& filename)
{
  // Try absolute path first
  for (const string& data_dir : Glib::get_system_data_dirs())
  {
    vector<string> path_builder{data_dir, "winegui", "images", filename};
    string file_path = Glib::build_path(G_DIR_SEPARATOR_S, path_builder);
    if (file_exists(file_path))
    {
      return file_path;
    }
  }

  // An uninstalled build can be started from outside its build directory.
  std::error_code ec;
  const auto executable = std::filesystem::read_symlink("/proc/self/exe", ec);
  if (!ec)
  {
    const auto source = executable.parent_path().parent_path().parent_path();
    const auto local = source / "images" / filename;
    if (file_exists((source / "src/main_window.cc").string()) && file_exists(local.string()))
      return local.string();
  }

  // Try local path if the images are not installed (yet)
  // When working directory is in the build folder (relative path)
  string file_path = Glib::build_filename("../images", filename);
  // When working directory is in the build/bin folder (relative path)
  string file_path2 = Glib::build_filename("../../images", filename);
  if (file_exists(file_path))
  {
    return file_path;
  }
  else if (file_exists(file_path2))
  {
    return file_path2;
  }
  else
  {
    return "";
  }
}

/**
 * \brief Get path to the bundled DXVK GPU test application (d3d11-triangle.exe),
 * located in a global data directory (like /usr/share)
 * \return Absolute path to the DXVK test executable (or empty string if not found)
 */
string Helper::get_dxvk_test_location()
{
  static const string filename = "d3d11-triangle.exe";
  // Try absolute path first
  for (const string& data_dir : Glib::get_system_data_dirs())
  {
    vector<string> path_builder{data_dir, "winegui", "apps", filename};
    string file_path = Glib::build_path(G_DIR_SEPARATOR_S, path_builder);
    if (file_exists(file_path))
    {
      return file_path;
    }
  }

  // Try local path if the apps are not installed (yet)
  // When working directory is in the build folder (relative path)
  string file_path = Glib::build_filename("../apps", filename);
  // When working directory is in the build/bin folder (relative path)
  string file_path2 = Glib::build_filename("../../apps", filename);
  if (file_exists(file_path))
  {
    // Canonicalize the relative path, since the path is passed to Wine as command argument
    return Glib::canonicalize_filename(file_path);
  }
  else if (file_exists(file_path2))
  {
    return Glib::canonicalize_filename(file_path2);
  }
  else
  {
    return "";
  }
}

/**
 * \brief Copy the bundled DXVK GPU test into WineGUI's user data directory for GE-Proton.
 *
 * UMU cannot expose an application directory below /usr inside its container. Installed
 * WineGUI packages keep the test and its native DLLs below /usr/share, so stage the complete
 * test payload below the user's WineGUI data directory before launching it through UMU.
 * \param[in] executable_path Absolute path to the bundled d3d11-triangle executable
 * \return Absolute path to the staged executable
 */
string Helper::prepare_dxvk_test_for_geproton(const string& executable_path)
{
  static std::mutex staging_mutex;
  const std::lock_guard<std::mutex> lock(staging_mutex);
  const std::filesystem::path source_executable(executable_path);
  if (source_executable.filename() != "d3d11-triangle.exe")
    throw std::runtime_error("Could not prepare the bundled GPU test: unexpected executable name.");

  const std::filesystem::path source_directory = source_executable.parent_path();
  const std::filesystem::path target_directory = std::filesystem::path(WineGuiDataDir) / "apps" / "dxvk-test";
  const std::array<const char*, 4> payload{"d3d11-triangle.exe", "d3d11.dll", "d3dcompiler_47.dll", "dxgi.dll"};
  std::error_code error_code;
  std::filesystem::create_directories(target_directory, error_code);
  if (error_code)
    throw std::runtime_error("Could not prepare the bundled GPU test in WineGUI's user data directory: " + error_code.message());

  for (const char* filename : payload)
  {
    const std::filesystem::path source = source_directory / filename;
    const std::filesystem::path target = target_directory / filename;
    if (!std::filesystem::is_regular_file(source, error_code) || error_code)
      throw std::runtime_error("Could not prepare the bundled GPU test: required file is missing: " + source.string());

    bool requires_copy = !std::filesystem::is_regular_file(target, error_code) || error_code;
    error_code.clear();
    if (!requires_copy)
    {
      const std::uintmax_t source_size = std::filesystem::file_size(source, error_code);
      if (error_code)
        throw std::runtime_error("Could not inspect the bundled GPU test: " + error_code.message());
      const std::uintmax_t target_size = std::filesystem::file_size(target, error_code);
      requires_copy = error_code || source_size != target_size;
      error_code.clear();
      if (!requires_copy)
      {
        const std::filesystem::file_time_type source_time = std::filesystem::last_write_time(source, error_code);
        if (error_code)
          throw std::runtime_error("Could not inspect the bundled GPU test: " + error_code.message());
        const std::filesystem::file_time_type target_time = std::filesystem::last_write_time(target, error_code);
        requires_copy = error_code || source_time != target_time;
      }
    }
    error_code.clear();
    if (!requires_copy)
      continue;

    const std::filesystem::path temporary = target.string() + ".tmp-" + std::to_string(getpid());
    std::filesystem::copy_file(source, temporary, std::filesystem::copy_options::overwrite_existing, error_code);
    if (error_code)
      throw std::runtime_error("Could not prepare the bundled GPU test: " + error_code.message());
    std::filesystem::rename(temporary, target, error_code);
    if (error_code)
    {
      std::filesystem::remove(temporary);
      throw std::runtime_error("Could not activate the bundled GPU test: " + error_code.message());
    }
  }
  return (target_directory / source_executable.filename()).string();
}

/**
 * \brief Check if the prefix is equal to the default wine bottle path (~/.wine)
 * \return True if it's the default wine bottle path, otherwise false
 */
bool Helper::is_default_wine_bottle(const string& prefix_path)
{
  return (prefix_path.compare(DefaultBottleWineDir) == 0);
}

/**
 * \brief Encode text string for GTK (eg. ampersand-character)
 * \param[in] text String that needs to be encoded
 * \return Encoded string
 */
string Helper::encode_text(const string& text)
{
  string buffer;
  buffer.reserve(text.size() + 5);
  for (size_t pos = 0; pos != text.size(); ++pos)
  {
    switch (text[pos])
    {
    case '&':
      buffer.append("&amp;");
      break;
    default:
      buffer.append(&text[pos], 1);
      break;
    }
  }
  return buffer;
}

/**
 * \brief Try to guess the file type/MIME type based on the file extension. Then return the corresponding icon for it.
 * \param[in] filename Filename or full path including the file extension
 * \return File icon
 */
string Helper::string_to_icon(const std::string& filename)
{
  string icon;
  // Get file extension
  string ext;
  size_t dot_pos = filename.find_last_of('.');
  if (dot_pos != string::npos)
  {
    ext = filename.substr(dot_pos + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
  }
  if (ext == "url")
  {
    icon = "url";
  }
  else if (ext == "htm" || ext == "html" || ext == "xhtml" || ext == "css" || ext == "js")
  {
    icon = "html_document";
  }
  else if (ext == "mp3" || ext == "mp4" || ext == "flact" || ext == "mpg" || ext == "mpeg" || ext == "ogg" || ext == "mov" || ext == "webm" ||
           ext == "wav" || ext == "mpa" || ext == "wma" || ext == "wpl" || ext == "mid" || ext == "midi" || ext == "aif" || ext == "cda" ||
           ext == "avi" || ext == "h264" || ext == "m4v" || ext == "mkv" || ext == "rm")
  {
    icon = "multimedia_file";
  }
  else if (ext == "png" || ext == "tif" || ext == "tiff" || ext == "jpg" || ext == "jpeg" || ext == "ai" || ext == "bmp" || ext == "gif" ||
           ext == "ps" || ext == "psd" || ext == "svg" || ext == "webp")
  {
    icon = "image_file";
  }
  else if (ext == "pdf" || ext == "ps" || ext == "eps")
  {
    icon = "pdf_file";
  }
  else if (ext == "doc" || ext == "docx" || ext == "docm" || ext == "dotx" || ext == "dotm" || ext == "docb" || ext == "dot" || ext == "odt")
  {
    icon = "word_document";
  }
  else if (ext == "ppt" || ext == "pptx" || ext == "potx" || ext == "ppsx" || ext == "ppsm" || ext == "ppa" || ext == "pptm" || ext == "pps" ||
           ext == "odp")
  {
    icon = "powerpoint_document";
  }
  else if (ext == "xls" || ext == "xlt" || ext == "xlsm" || ext == "xlsx" || ext == "csv" || ext == "xla" || ext == "xlsb" || ext == "xltx" ||
           ext == "ods")
  {
    icon = "excel_document";
  }
  else if (ext == "txt" || ext == "h" || ext == "c" || ext == "cc" || ext == "cpp" || ext == "cgi" || ext == "py" || ext == "class" || ext == "pl" ||
           ext == "cs" || ext == "java" || ext == "php" || ext == "sh" || ext == "swift" || ext == "text" || ext == "md" || ext == "vb" ||
           ext == "vbe" || ext == "vbs" || ext == "vbscript" || ext == "ws" || ext == "wsf" || ext == "wsh")
  {
    icon = "text_file";
  }
  else if (ext == "rtf")
  {
    icon = "wordpad";
  }
  else if (ext == "msi" || ext == "msp" || ext == "mst" || ext == "inf1" || ext == "paf")
  {
    icon = "installer_file";
  }
  else if (ext == "hlp")
  {
    icon = "help_file";
  }
  else if (ext == "lnk")
  {
    icon = "link_file";
  }
  else if (ext == "desktop" || ext == "exe" || ext == "bat" || ext == "bin" || ext == "cmd" || ext == "com")
  {
    icon = "default_app_file";
  }
  else
  {
    // Unknown icon
    icon = "unknown_file";
  }
  return icon;
}

/**
 * \brief Build a self-contained command line for a freedesktop `.desktop` Exec= field.
 * This reproduces the same command WineGUI assembles at runtime (see BottleManager::run_program),
 * so the resulting shortcut runs the application under the correct Wine prefix/binary/env even when
 * WineGUI itself is not running.
 * \param[in] wine_64_bit If true use the Wine 64-bit binary, false use the 32-bit binary
 * \param[in] prefix_path The Wine prefix (WINEPREFIX) of the bottle
 * \param[in] wine_bin_path Optional custom Wine binary directory of the bottle (empty = use global Wine)
 * \param[in] command The application command (Unix path, Windows-style command like 'notepad', or the Winetricks command)
 * \param[in] env_vars Additional environment variables to set for the bottle
 * \return A single command line suitable for a `.desktop` Exec= line
 */
string Helper::build_desktop_exec_line(bool wine_64_bit,
                                       const string& prefix_path,
                                       const string& wine_bin_path,
                                       const string& command,
                                       const vector<pair<string, string>>& env_vars,
                                       int cpu_core_limit)
{
  const int effective_cpu_core_limit = get_effective_cpu_core_limit(cpu_core_limit);

  string shell_command = "env WINEPREFIX=" + shell_quote(prefix_path) + " ";
  for (const auto& [key, value] : env_vars)
    shell_command += key + "=" + shell_quote(value) + " ";

  if (is_geproton_runner(wine_bin_path) && get_windows_bitness(prefix_path) == BottleTypes::Bit::win32)
    throw std::runtime_error("GE-Proton supports only 64-bit WineGUI bottles. Use a regular Wine runner for a true 32-bit bottle.");

  const auto bit = system_bitness(prefix_path, wine_bin_path);
  const string runner_command = command.ends_with("winetricks --gui -q")
                                    ? build_winetricks_command(wine_bin_path, "--gui -q", wine_64_bit, bit)
                                    : build_runner_command(wine_64_bit, wine_bin_path, build_wine_launch_command(command), bit);
  shell_command += apply_cpu_core_limit(runner_command, effective_cpu_core_limit);

  // Desktop Exec is an argument vector, not a shell command. Decode our shell quoting,
  // then encode each argument using desktop-entry quoting and literal percent escaping.
  string desktop_command;
  for (const auto& argument : Glib::shell_parse_argv(shell_command))
  {
    if (!desktop_command.empty())
      desktop_command += ' ';
    desktop_command += '"';
    for (const char character : argument)
    {
      if (character == '%')
        desktop_command += '%';
      if (character == '"' || character == '\\' || character == '$' || character == '`')
        desktop_command += '\\';
      desktop_command += character;
    }
    desktop_command += '"';
  }
  return desktop_command;
}

// Only update a launcher belonging to this machine and application. The
// display name alone is ambiguous after filename sanitisation.
static bool same_launcher(const string& path, const string& prefix, const string& id, const Glib::KeyFile& entry)
{
  try
  {
    auto existing = Glib::KeyFile::create();
    existing->load_from_file(path);
    if (!existing->get_boolean("Desktop Entry", "X-WineGUI-Managed") ||
        existing->get_string("Desktop Entry", "X-WineGUI-BottlePath").raw() != prefix ||
        existing->get_string("Desktop Entry", "X-WineGUI-ApplicationId").raw() != id)
      return false;
    return !id.empty() || (existing->get_string("Desktop Entry", "Name") == entry.get_string("Desktop Entry", "Name") &&
                           existing->get_string("Desktop Entry", "X-WineGUI-ApplicationCommand") ==
                               entry.get_string("Desktop Entry", "X-WineGUI-ApplicationCommand"));
  }
  catch (const Glib::Error&)
  {
    return false;
  }
}

/**
 * \brief Create a freedesktop `.desktop` shortcut file on disk (eg. in the applications menu or on the desktop)
 * \param[in] target_dir Directory the `.desktop` file is written to (created if it doesn't exist)
 * \param[in] file_basename The `.desktop` file name (including the .desktop extension)
 * \param[in] app_name The application name (Name= field)
 * \param[in] comment Optional description (Comment= field)
 * \param[in] exec_line The self-contained command line (Exec= field), see build_desktop_exec_line()
 * \param[in] icon Icon name or absolute path to an icon file (Icon= field)
 * \param[in] bottle_name Optional bottle name, stored as a marker (X-WineGUI-Bottle= field)
 * \param[in] make_executable If true, mark the file as executable and trusted (needed for desktop icons)
 * \return true if successfully written, otherwise false
 */
bool Helper::create_desktop_file(const string& target_dir,
                                 const string& file_basename,
                                 const string& app_name,
                                 const string& comment,
                                 const string& exec_line,
                                 const string& icon,
                                 const string& bottle_name,
                                 bool make_executable,
                                 const string& bottle_path,
                                 const string& application_command,
                                 const string& application_id)
{
  // Ensure the target directory exists
  if (!dir_exists(target_dir))
  {
    if (!create_dir(target_dir))
    {
      std::cerr << "ERROR: Could not create directory for desktop shortcut: " << target_dir << std::endl;
      return false;
    }
  }

  string file_path = Glib::build_filename(target_dir, file_basename);

  string contents = "[Desktop Entry]\n";
  contents += "Type=Application\n";
  contents += "Name=" + app_name + "\n";
  if (!comment.empty())
    contents += "Comment=" + comment + "\n";

  if (!icon.empty())
    contents += "Icon=" + icon + "\n";
  contents += "Terminal=false\n";
  contents += "Categories=Wine;\n";
  if (!bottle_name.empty())
    contents += "X-WineGUI-Bottle=" + bottle_name + "\n";
  if (!bottle_path.empty() && !application_command.empty())
  {
    gchar* encoded_command = g_base64_encode(reinterpret_cast<const guchar*>(application_command.data()), application_command.size());
    contents += "X-WineGUI-Managed=true\n";
    contents += "X-WineGUI-BottlePath=" + bottle_path + "\n";
    contents += "X-WineGUI-ApplicationCommand=" + string(encoded_command) + "\n";
    g_free(encoded_command);
  }

  try
  {
    auto desktop_entry = Glib::KeyFile::create();
    desktop_entry->load_from_data(contents);
    desktop_entry->set_string("Desktop Entry", "Exec", exec_line);
    // An explicit empty ID marks a non-custom app. Only older exports omit this key.
    if (!bottle_path.empty() && !application_command.empty())
    {
      desktop_entry->set_string("Desktop Entry", "X-WineGUI-ApplicationId", application_id);
      namespace fs = std::filesystem;
      const auto base = fs::path(file_path).replace_extension().string();
      for (unsigned index = 2;; ++index)
      {
        const auto status = fs::symlink_status(file_path);
        if (!fs::exists(status) || (fs::is_regular_file(status) && same_launcher(file_path, bottle_path, application_id, *desktop_entry)))
          break;
        file_path = base + "-" + std::to_string(index) + ".desktop";
      }
    }
    Helper::write_file(file_path, desktop_entry->to_data());
  }
  catch (const Glib::Error& error)
  {
    std::cerr << "ERROR: Could not write desktop shortcut file (" << file_path << "): " << error.what() << std::endl;
    return false;
  }

  if (make_executable)
  {
    // Make the file executable (0755), required for desktop icons to be launchable
    if (chmod(file_path.c_str(), S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH) != 0)
    {
      std::cerr << "WARN: Could not set executable bit on desktop shortcut file: " << file_path << std::endl;
    }
    // Mark the file as trusted, so (GNOME) file managers don't show an "untrusted" prompt
    try
    {
      auto file = Gio::File::create_for_path(file_path);
      file->set_attribute_string("metadata::trusted", "true", Gio::FileQueryInfoFlags::NONE);
    }
    catch (const Glib::Error& error)
    {
      // Best-effort only, ignore failure
    }
  }

  return true;
}

// Older managed exports have no ID. Link them only when both the original name
// and command identify exactly one custom application in this prefix.
static const ApplicationData*
find_exported_application(const Glib::RefPtr<Glib::KeyFile>& file, const std::map<int, ApplicationData>& apps, const string& command)
{
  const bool legacy = !file->has_key("Desktop Entry", "X-WineGUI-ApplicationId");
  const string id = legacy ? string{} : file->get_string("Desktop Entry", "X-WineGUI-ApplicationId").raw();
  if (!legacy && id.empty())
    return nullptr;
  const auto name = file->get_string("Desktop Entry", "Name").raw();
  const ApplicationData* match = nullptr;
  for (const auto& [_, app] : apps)
  {
    if (app.id.empty() || (legacy ? app.name != name || app.command != command : app.id != id))
      continue;
    if (match)
      return nullptr;
    match = &app;
  }
  return match;
}

// Legacy shortcuts without a recoverable command can only have their prefix updated.
static std::optional<string>
exported_command(const Glib::RefPtr<Glib::KeyFile>& keyfile, bool managed, const std::map<int, ApplicationData>& app_list)
{
  std::optional<string> command;
  if (managed && keyfile->has_key("Desktop Entry", "X-WineGUI-ApplicationCommand"))
  {
    gsize decoded_size = 0;
    guchar* decoded = g_base64_decode(keyfile->get_string("Desktop Entry", "X-WineGUI-ApplicationCommand").c_str(), &decoded_size);
    command.emplace(reinterpret_cast<const char*>(decoded), decoded_size);
    g_free(decoded);
  }
  else
    command = get_legacy_shortcut_command(keyfile->get_string("Desktop Entry", "Exec"));

  if (command)
  {
    if (const auto* app = find_exported_application(keyfile, app_list, *command))
    {
      command = app->command;
      keyfile->set_string("Desktop Entry", "X-WineGUI-ApplicationId", app->id);
      keyfile->set_string("Desktop Entry", "Name", app->name);
      keyfile->set_string("Desktop Entry", "Comment", app->description);
    }
  }
  return command;
}

void Helper::finish_machine_edit(const string& old_name,
                                 const string& old_prefix,
                                 const BottleConfigData& config,
                                 const std::map<int, ApplicationData>& apps,
                                 const string& prefix,
                                 const MachineIcon::Change& icon)
{
  // Only this save knows the old prefix. Migrate launchers before any optional icon write can fail.
  const auto stale = refresh_managed_shortcuts(old_name, old_prefix, config, apps, prefix);
  string message;
  if (!stale.empty())
  {
    message = "The machine was saved, but WineGUI could not refresh these shortcuts:";
    for (const auto& shortcut : stale)
      message += "\n" + shortcut;
    message += "\n\nRecreate those shortcuts manually.";
  }
  try
  {
    MachineIcon::save({config.library.machine_id, prefix}, icon);
  }
  catch (const std::exception& error)
  {
    if (!message.empty())
      message += "\n\n";
    message += string("Could not save the machine icon: ") + error.what();
  }
  if (!message.empty())
    throw std::runtime_error(message);
}

vector<string> Helper::refresh_managed_shortcuts(const string& old_bottle_name,
                                                 const string& old_prefix_path,
                                                 const BottleConfigData& bottle_config,
                                                 const std::map<int, ApplicationData>& app_list,
                                                 const string& new_prefix_path,
                                                 std::set<string>* deferred_winetricks)
{
  // Never rebuild a working desktop entry from incomplete or fallback settings.
  if (!bottle_config.load_error.empty())
    return {};
  vector<string> failures;
  vector<string> directories{Glib::build_filename(Glib::get_user_data_dir(), "applications")};
  string desktop_dir = Glib::get_user_special_dir(Glib::UserDirectory::DESKTOP);
  if (desktop_dir.empty())
    desktop_dir = Glib::build_filename(Glib::get_home_dir(), "Desktop");
  directories.push_back(desktop_dir);

  for (const string& directory : directories)
  {
    if (!dir_exists(directory))
      continue;
    Glib::Dir entries(directory);
    for (const string& filename : entries)
    {
      if (!filename.starts_with("winegui-") || !filename.ends_with(".desktop"))
        continue;
      const string path = Glib::build_filename(directory, filename);
      try
      {
        auto keyfile = Glib::KeyFile::create();
        keyfile->load_from_file(path);
        const string original_contents = keyfile->to_data();
        if (!keyfile->has_group("Desktop Entry"))
          continue;

        const bool managed = keyfile->has_key("Desktop Entry", "X-WineGUI-Managed") && keyfile->get_boolean("Desktop Entry", "X-WineGUI-Managed");
        if (managed)
        {
          if (!keyfile->has_key("Desktop Entry", "X-WineGUI-BottlePath") ||
              keyfile->get_string("Desktop Entry", "X-WineGUI-BottlePath").raw() != old_prefix_path)
            continue;
        }
        else
        {
          // v4.0–4.4 exports only marked the display name. Require the exact
          // leading assignment those versions wrote, including the closing quote.
          if (keyfile->has_key("Desktop Entry", "X-WineGUI-Managed") || old_prefix_path.empty() ||
              !keyfile->has_key("Desktop Entry", "X-WineGUI-Bottle") ||
              keyfile->get_string("Desktop Entry", "X-WineGUI-Bottle").raw() != old_bottle_name || !keyfile->has_key("Desktop Entry", "Exec") ||
              !keyfile->get_string("Desktop Entry", "Exec").raw().starts_with("env WINEPREFIX=\"" + old_prefix_path + "\" "))
            continue;
        }

        if (auto resolved = exported_command(keyfile, managed, app_list))
        {
          auto& command = *resolved;
          rebase_command(command, old_prefix_path, new_prefix_path);

          // On first startup, ordinary Wine may still be waiting for the
          // Winetricks download. GE-Proton supplies its own integration.
          if (deferred_winetricks && command.ends_with("winetricks --gui -q") && !is_geproton_runner(bottle_config.wine_bin_path) &&
              !file_exists(WinetricksExecutable))
          {
            deferred_winetricks->insert(new_prefix_path);
            continue;
          }
          const string exec_line = build_desktop_exec_line(bottle_config.use_wine64, new_prefix_path, bottle_config.wine_bin_path, command,
                                                           bottle_config.env_vars, bottle_config.cpu_core_limit);
          gchar* encoded_command = g_base64_encode(reinterpret_cast<const guchar*>(command.data()), command.size());
          keyfile->set_string("Desktop Entry", "Exec", exec_line);
          keyfile->set_string("Desktop Entry", "X-WineGUI-Bottle", bottle_config.name);
          keyfile->set_boolean("Desktop Entry", "X-WineGUI-Managed", true);
          keyfile->set_string("Desktop Entry", "X-WineGUI-BottlePath", new_prefix_path);
          keyfile->set_string("Desktop Entry", "X-WineGUI-ApplicationCommand", encoded_command);
          g_free(encoded_command);
        }
        else
        {
          string legacy_exec = keyfile->get_string("Desktop Entry", "Exec");
          if (old_prefix_path == new_prefix_path || old_prefix_path.empty())
            continue;

          size_t prefix_position = legacy_exec.find(old_prefix_path);
          if (prefix_position == string::npos)
            continue;
          bool replaced_prefix = false;
          while (prefix_position != string::npos)
          {
            const size_t prefix_end = prefix_position + old_prefix_path.size();
            const bool starts_at_boundary = prefix_position == 0 || std::isspace(static_cast<unsigned char>(legacy_exec[prefix_position - 1])) ||
                                            legacy_exec[prefix_position - 1] == '=' || legacy_exec[prefix_position - 1] == '\'' ||
                                            legacy_exec[prefix_position - 1] == '"';
            const bool ends_at_boundary = prefix_end == legacy_exec.size() || legacy_exec[prefix_end] == '/' ||
                                          std::isspace(static_cast<unsigned char>(legacy_exec[prefix_end])) || legacy_exec[prefix_end] == '\'' ||
                                          legacy_exec[prefix_end] == '"';
            if (starts_at_boundary && ends_at_boundary)
            {
              legacy_exec.replace(prefix_position, old_prefix_path.size(), new_prefix_path);
              replaced_prefix = true;
              prefix_position = legacy_exec.find(old_prefix_path, prefix_position + new_prefix_path.size());
            }
            else
            {
              prefix_position = legacy_exec.find(old_prefix_path, prefix_position + old_prefix_path.size());
            }
          }
          if (!replaced_prefix)
            continue;
          keyfile->set_string("Desktop Entry", "Exec", legacy_exec);
          keyfile->set_string("Desktop Entry", "X-WineGUI-Bottle", bottle_config.name);
        }

        if (keyfile->to_data().raw() == original_contents)
          continue;

        struct stat file_stat{};
        const bool has_mode = stat(path.c_str(), &file_stat) == 0;
        const string temporary_path = path + ".winegui.tmp";
        keyfile->save_to_file(temporary_path);
        if (has_mode)
          chmod(temporary_path.c_str(), file_stat.st_mode);

        const string app_name = keyfile->get_string("Desktop Entry", "Name");
        const string new_filename = "winegui-" + to_filename_part(bottle_config.name) + "-" + to_filename_part(app_name) + ".desktop";
        string new_path = Glib::build_filename(directory, new_filename);
        // Keep a disambiguated filename when another launcher owns the preferred one.
        if (new_path != path && std::filesystem::exists(std::filesystem::symlink_status(new_path)))
          new_path = path;
        if (rename(temporary_path.c_str(), new_path.c_str()) != 0)
          throw std::runtime_error("Could not replace shortcut: " + path);
        if (new_path != path)
          unlink(path.c_str());
      }
      catch (const std::exception&)
      {
        failures.push_back(path);
      }
    }
  }
  return failures;
}

/**
 * \brief Sanitize a string so it can be safely used as part of a file name (eg. for a .desktop file)
 * \param[in] input The input string
 * \return The sanitized string (lower-case, only alphanumerics/dash/underscore, spaces become dashes)
 */
string Helper::to_filename_part(const string& input)
{
  string result;
  result.reserve(input.size());
  for (char c : input)
  {
    unsigned char uc = static_cast<unsigned char>(c);
    if (std::isalnum(uc))
      result += static_cast<char>(std::tolower(uc));
    else if (c == '-' || c == '_')
      result += c;
    else if (c == ' ')
      result += '-';
    // else: drop the character
  }
  if (result.empty())
    result = "shortcut";
  return result;
}

/****************************************************************************
 *  Private methods                                                         *
 ****************************************************************************/

/**
 * \brief Execute command on terminal. Returns both the exit code as well as stdout output.
 * Note: Redirect stderr to stdout (2>&1), if you want stderr as well.
 * Usage: const auto& [exit_code, output] = exec("echo 1");
 * \param[in] command The command to be executed
 * \throws runtime_error when popen failed (empty pipe pointer)
 * \return Exit code and terminal stdout output as a pair
 */
std::pair<int, string> Helper::exec(const string& command)
{
  int exit_code = -1;
  string output = "";

  // local scope kicks off pclose before returning exit_code
  {
    std::array<char, 128> buffer{};
    // And use the standard C pclose method during stream closure.
    auto deleter = [&exit_code](std::FILE* ptr) { exit_code = pclose(ptr); };

    // Execute command using popen,
    std::unique_ptr<std::FILE, decltype(deleter)> pipe(popen(command.c_str(), "r"), deleter);
    if (!pipe)
    {
      throw std::runtime_error("popen() failed!");
    }
    while (std::fgets(buffer.data(), buffer.size(), pipe.get()) != nullptr)
    {
      output += buffer.data();
    }
  }
  return std::make_pair(exit_code, output);
}

/**
 * \brief Execute command on terminal, give user an error message when exit code is non-zero.
 * Returns stdout output. Redirect stderr to stdout (2>&1), if you want stderr as well.
 * \param[in] command The command to be executed
 * \throws runtime_error when popen failed (empty pipe pointer)
 * \return Terminal stdout output
 */
string Helper::exec_error_message(const string& command)
{
  // Max 128 characters
  std::array<char, 128> buffer;
  string output = "";

  // Execute command using popen
  struct custom_file_deleter
  {
    void operator()(std::FILE* fp)
    {
      // Use a custom close file function during the pipe close (close_exec_stream)
      // See close_exec_stream below.
      Helper::close_exec_stream(fp);
    }
  };
  using unique_file_custom_deleter = std::unique_ptr<std::FILE, custom_file_deleter>;
  unique_file_custom_deleter pipe{popen(command.c_str(), "r")};
  if (!pipe)
  {
    throw std::runtime_error("popen() failed!");
  }
  while (fgets(buffer.data(), buffer.size(), pipe.get()) != nullptr)
  {
    output += buffer.data();
  }
  return output;
}

/**
 * Custom pclose method, which is executed during the stream closure of C popen command.
 * Check on pclose return value, signal a failure/pop-up to the user, when exit-code is non-zero.
 */
int Helper::close_exec_stream(std::FILE* file)
{
  if (file)
  {
    if (pclose(file) != 0)
    {
      // Dispatcher will run the connected slot in the main loop,
      // instead of the same context/thread in case of a signal.emit() call.
      // This is needed because the CloseFile is called in a different context then usual!
      // Signal error message to the user:
      Helper::get_instance().failure_on_exec.emit();
    }
  }
  return 0; // Just always return OK
}

/**
 * \brief Write C buffer (gchar *) to file
 * \param[in] filename Filename
 * \param[in] contents - File data
 * \throw Glib::FileError
 * \return True when successful otherwise False
 */
void Helper::write_file(const string& filename, const string& contents)
{
  Glib::file_set_contents(filename, contents);
}

/**
 * \brief Read file from disk
 * \param[in] filename Filename
 * \throw Glib::FileError
 * \return The file contents
 */
string Helper::read_file(const string& filename)
{
  return Glib::file_get_contents(filename);
}

/**
 * \brief Get current Windows OS version
 * \param[in] prefix_path Bottle prefix
 * \throws runtime_error when Windows registry could not be opened or could not determine Windows version
 * \return Return the Windows OS version
 */
BottleTypes::Windows Helper::get_windows_version(const string& prefix_path)
{
  // Trying user registry first
  string user_reg_file_path = Glib::build_filename(prefix_path, UserReg);

  string win_version = Helper::get_reg_value(user_reg_file_path, RegKeyWine, RegNameWindowsVersion);
  if (!win_version.empty())
  {
    for (unsigned int i = 0; i < WindowsStructSize; i++)
    {
      // Check if Windows version matches the win_version string
      if (((WindowsVersions[i].version).compare(win_version) == 0))
      {
        return WindowsVersions[i].windows;
      }
    }
  }

  // Trying system registry
  string system_reg_file_path = Glib::build_filename(prefix_path, SystemReg);
  string version = Helper::get_reg_value(system_reg_file_path, RegKeyNameNT, RegNameNTVersion);
  if (!version.empty())
  {
    string build_number_nt = Helper::get_reg_value(system_reg_file_path, RegKeyNameNT, RegNameNTBuildNumber);
    string type_nt = Helper::get_reg_value(system_reg_file_path, RegKeyType, RegNameProductType);
    if (type_nt.empty())
    {
      // Check the second registry location
      type_nt = Helper::get_reg_value(system_reg_file_path, RegKeyType2, RegNameProductType);
    }
    // Find the correct Windows version, comparing the version, build number and NT type (if present)
    for (unsigned int i = 0; i < WindowsStructSize; i++)
    {
      // Check if version + build number matches
      if (((WindowsVersions[i].versionNumber).compare(version) == 0) && ((WindowsVersions[i].buildNumber).compare(build_number_nt) == 0))
      {
        if (!type_nt.empty())
        {
          if ((WindowsVersions[i].productType).compare(type_nt) == 0)
          {
            return WindowsVersions[i].windows;
          }
        }
        else
        {
          return WindowsVersions[i].windows;
        }
      }

      // Fall-back - return the Windows version based on build NT number, even if the version number doesn't exactly match
      for (unsigned int x = 0; x < WindowsStructSize; x++)
      {
        // Check if build number matches
        if ((WindowsVersions[x].buildNumber).compare(build_number_nt) == 0)
        {
          if (!type_nt.empty())
          {
            if ((WindowsVersions[x].productType).compare(type_nt) == 0)
            {
              return WindowsVersions[x].windows;
            }
          }
        }
      }
    }

    // Fall-back of fall-back - return the Windows version based on version number, even if the build NT number doesn't exactly match
    for (unsigned int y = 0; y < WindowsStructSize; y++)
    {
      // Check if version matches
      if ((WindowsVersions[y].versionNumber).compare(version) == 0)
      {
        if (!type_nt.empty())
        {
          if ((WindowsVersions[y].productType).compare(type_nt) == 0)
          {
            return WindowsVersions[y].windows;
          }
        }
        else
        {
          return WindowsVersions[y].windows;
        }
      }
    }
  }
  else if (!(version = Helper::get_reg_value(system_reg_file_path, RegKeyName9x, RegName9xVersion)).empty())
  {
    string current_version = "";
    string current_build_number = "";
    vector<string> version_list = split(version, '.');
    // Only get minor & major
    if (sizeof(version_list) >= 2)
    {
      current_version = version_list.at(0) + '.' + version_list.at(1);
    }
    // Get build number
    if (sizeof(version_list) >= 3)
    {
      current_build_number = version_list.at(2);
    }

    // Find Windows version
    for (unsigned int i = 0; i < WindowsStructSize; i++)
    {
      // Check if version + build number matches
      if (((WindowsVersions[i].versionNumber).compare(current_version) == 0) && ((WindowsVersions[i].buildNumber).compare(current_build_number) == 0))
      {
        return WindowsVersions[i].windows;
      }
    }

    // Fall-back to default Windows version, even if the build number doesn't match
    return WineDefaults::WindowsOs;
  }
  else
  {
    throw std::runtime_error("Could not determine Windows version, we assume " + BottleTypes::to_string(WineDefaults::WindowsOs) +
                             ". Wine machine: " + get_folder_name(prefix_path) + "\n\nFull location: " + prefix_path);
  }
  // Function didn't return before (meaning no match found)
  throw std::runtime_error("Could not determine Windows version, we assume " + BottleTypes::to_string(WineDefaults::WindowsOs) +
                           ". Wine machine: " + get_folder_name(prefix_path) + "\n\nFull location: " + prefix_path);
}

/**
 * \brief Get the Winetrick version
 * \return The version of Winetricks, or otherwise "unknown"
 */
string Helper::get_winetricks_version()
{
  string version = "unknown";
  if (file_exists(WinetricksExecutable))
  {
    const auto& [exit_code, output] = exec(WinetricksExecutable + " --version");
    if (exit_code == 0 && !output.empty())
    {
      if (output.length() >= 8)
      {
        version = output.substr(0, 8); // Retrieve YYYYMMDD
      }
    }
  }
  return version;
}

/**
 * \brief Get a specific value from the Wine registry from disk
 * \param[in] file_path  File path of registry
 * \param[in] key_name   Full or part of the path of the key, always starting with '[' (eg. [Software\\\\Wine\\\\Explorer])
 * \param[in] value_name Specifies the registry value name (eg. Desktop)
 * \throws runtime_error when we couldn't load the Windows registry
 * \return Data of value name
 */
string Helper::get_reg_value(const string& file_path, const string& key_name, const string& value_name)
{
  string output;
  output.reserve(10);
  auto lines = get_reg_file_lines(file_path);
  if (lines)
  {
    bool match = false;
    for (const string& line : *lines)
    {
      if (!match)
      {
        match = line.starts_with(key_name);
      }
      else
      {
        string value_pattern = '"' + value_name + "\"=";
        std::size_t pos = line.find(value_pattern);
        if (pos != std::string::npos)
        {
          output = line.substr(pos + value_pattern.size());
          // Remove quotes
          output.erase(std::remove(output.begin(), output.end(), '\"'), output.end());
          break;
        }
      }
    }
  }
  else
  {
    std::cerr << "Error: Couldn't open registry file during get_reg_value(). Trying to read from file: " << file_path << "(using key: " << key_name
              << " and value: " << value_name << ")" << std::endl;
    throw std::runtime_error("Could not open registry file!");
  }
  return output;
}

/**
 * \brief Get subkeys from a specific key from the Wine registry from disk
 * \param[in] file_path  File path of registry
 * \param[in] key_name   Full or part of the path of the key, always starting with '[' (eg. [Software\\\\Wine\\\\Explorer])
 * \throws runtime_error when we couldn't load the Windows registry
 * \return List all the sub keys
 */
vector<string> Helper::get_reg_keys(const string& file_path, const string& key_name)
{
  vector<string> keys;
  keys.reserve(10);
  auto lines = get_reg_file_lines(file_path);
  if (lines)
  {
    bool match = false;
    for (const string& line : *lines)
    {
      if (!match)
      {
        match = line.starts_with(key_name);
      }
      else
      {
        if (line.empty())
          break; // End of key section in registry
        if (!line.starts_with('#'))
          keys.emplace_back(line);
      }
    }
  }
  else
  {
    std::cerr << "Error: Couldn't open registry file during get_reg_keys(). Trying to read from file: " << file_path << "(using key: " << key_name
              << ")" << std::endl;
    throw std::runtime_error("Could not open registry file!");
  }
  return keys;
}

/**
 * \brief Get subkeys name + data pairs from a specific key from the Wine registry from disk
 * \param[in] file_path  File path of registry
 * \param[in] key_name   Full or part of the path of the key, always starting with '[' (eg. [Software\\\\Wine\\\\Explorer])
 * \throws runtime_error when Windows registry could not be opened
 * \return List all the sub keys pairs (that is the value name + value data)
 */
vector<pair<string, string>> Helper::get_reg_keys_name_data_pair(const string& file_path, const string& key_name)
{
  return get_reg_keys_name_data_pair_filter(file_path, key_name);
}

/**
 * \brief Get subkeys name + data pairs from a specific key and filter on a specific value from the Wine registry from disk
 * \param[in] file_path  File path of registry
 * \param[in] key_name   Full or part of the path of the key, always starting with '[' (eg. [Software\\\\Wine\\\\Explorer])
 * \param[in] key_value_filter (Optionally) Return only key name + data pairs that matches the filter (default: "", meaning no filtering)
 * \throws runtime_error when Windows registry could not be opened
 * \return List all the sub keys pairs (that is the value name + value data))
 */
vector<pair<string, string>>
Helper::get_reg_keys_name_data_pair_filter(const string& file_path, const string& key_name, const string& key_value_filter)
{
  return get_reg_keys_name_data_pair_filter_ignore(file_path, key_name, key_value_filter);
}

/**
 * \brief Get subkeys name + data pairs from a specific key and filter on a specific value from the Wine registry from disk
 * \param[in] file_path  File path of registry
 * \param[in] key_name   Full or part of the path of the key, always starting with '[' (eg. [Software\\\\Wine\\\\Explorer])
 * \param[in] key_value_filter (Optionally) Return only key name + data pairs that matches the filter (default: "", meaning no additional
 * filtering)
 * \param[in] key_name_ignore_filter (Optionally) Filter-out the key names that contains the ignore filter (default: "", meaning everything will be
 * returned)
 * \throws runtime_error when we couldn't load the Windows registry
 * \return List all the sub keys pairs (that is the value name + value data)
 */
vector<pair<string, string>> Helper::get_reg_keys_name_data_pair_filter_ignore(const string& file_path,
                                                                               const string& key_name,
                                                                               const string& key_value_filter,
                                                                               const string& key_name_ignore_filter)
{
  vector<pair<string, string>> pairs;
  pairs.reserve(3);
  auto lines = get_reg_file_lines(file_path);
  if (lines)
  {
    bool match = false;
    for (string line : *lines)
    {
      if (!match)
      {
        match = line.starts_with(key_name);
      }
      else
      {
        if (line.empty())
          break; // End of key section in registry

        line = unescape_reg_key_data(line);
        // Skip '#' elements and if filter is not empty it will only continue if the line contains the filter string
        if (!line.starts_with('#') && (key_value_filter.empty() || line.find(key_value_filter) != string::npos) &&
            (key_name_ignore_filter.empty() || line.find(key_name_ignore_filter) == string::npos))
        {
          auto results = split(line, '"');
          if (results.size() >= 5)
          {
            auto key = results.at(1);
            key.erase(std::remove(key.begin(), key.end(), '\"'), key.end());
            auto value = results.at(3);
            value.erase(std::remove(value.begin(), value.end(), '\"'), value.end());
            pairs.emplace_back(std::make_pair(key, value));
          }
        }
      }
    }
  }
  else
  {
    std::cerr << "Error: Couldn't open registry file during get_reg_keys_name_data_pair_filter_ignore(). Trying to read from file: " << file_path
              << "(using key: " << key_name << ", key value filter: " << key_value_filter << " and key ignore filter: " << key_name_ignore_filter
              << ")" << std::endl;
    throw std::runtime_error("Could not open registry file!");
  }
  return pairs;
}

/**
 * \brief Get subkeys value data from a specific key from the Wine registry from disk
 * \param[in] file_path  File path of registry
 * \param[in] key_name   Full or part of the path of the key, always starting with '[' (eg. [Software\\\\Wine\\\\Explorer])
 * \throws runtime_error when Windows registry could not be opened
 * \return List all the sub keys value data (so everything after the = sign only)
 */
vector<string> Helper::get_reg_keys_value_data(const string& file_path, const string& key_name)
{
  return get_reg_keys_value_data_filter(file_path, key_name);
}

/**
 * \brief Get subkeys value data from a specific key and filter on a specific value from the Wine registry from disk
 * \param[in] file_path  File path of registry
 * \param[in] key_name   Full or part of the path of the key, always starting with '[' (eg. [Software\\\\Wine\\\\Explorer])
 * \param[in] key_value_filter (Optionally) Return only key value data that matches the filter (default: "", meaning no filtering)
 * \throws runtime_error when Windows registry could not be opened
 * \return List all the sub keys value data (so everything after the = sign only)
 */
vector<string> Helper::get_reg_keys_value_data_filter(const string& file_path, const string& key_name, const string& key_value_filter)
{
  return get_reg_keys_value_data_filter_ignore(file_path, key_name, key_value_filter);
}

/**
 * \brief Get subkeys value data from a specific key and filter on a specific value from the Wine registry from disk
 * \param[in] file_path  File path of registry
 * \param[in] key_name   Full or part of the path of the key, always starting with '[' (eg. [Software\\\\Wine\\\\Explorer])
 * \param[in] key_value_filter (Optionally) Return only key value data that matches the filter (default: "", meaning no additional filtering)
 * \param[in] key_name_ignore_filter (Optionally) Filter-out the key names that contains the ignore filter (default: "", meaning everything will be
 * returned)
 * \throws runtime_error when we couldn't load the Windows registry
 * \return List all the sub keys value data (so everything after the = sign only)
 */
vector<string> Helper::get_reg_keys_value_data_filter_ignore(const string& file_path,
                                                             const string& key_name,
                                                             const string& key_value_filter,
                                                             const string& key_name_ignore_filter)
{
  vector<string> keys;
  keys.reserve(10);
  auto lines = get_reg_file_lines(file_path);
  if (lines)
  {
    bool match = false;
    for (string line : *lines)
    {
      if (!match)
      {
        match = line.starts_with(key_name);
      }
      else
      {
        if (line.empty())
          break; // End of key section in registry

        line = unescape_reg_key_data(line);
        // Skip '#' elements and if filter is not empty it will only continue if the line contains the filter string
        if (!line.starts_with('#') && (key_value_filter.empty() || line.find(key_value_filter) != string::npos) &&
            (key_name_ignore_filter.empty() || line.find(key_name_ignore_filter) == string::npos))
        {
          auto results = split(line, '"');
          if (results.size() >= 5)
          {
            line = results.at(3);
            line.erase(std::remove(line.begin(), line.end(), '\"'), line.end());
            keys.emplace_back(line);
          }
        }
      }
    }
  }
  else
  {
    std::cerr << "Error: Couldn't open registry file during get_reg_keys_value_data_filter_ignore(). Trying to read from file: " << file_path
              << "(using key: " << key_name << ", key value filter: " << key_value_filter << " and key ignore filter: " << key_name_ignore_filter
              << ")" << std::endl;
    throw std::runtime_error("Could not open registry file!");
  }
  return keys;
}

/**
 * \brief Get the 'Bottle Name' (directory) from the full prefix path
 *  Can be used as fall-back.
 * \param[in] prefix_path   Full bottle prefix path
 * \return Bottle directory name
 */
string Helper::get_bottle_dir_from_prefix(const string& prefix_path)
{
  string name = "- Unknown -";
  string path = prefix_path;

  // Remove trailing slashes
  while (!path.empty() && path.back() == G_DIR_SEPARATOR_S[0])
  {
    path.pop_back();
  }

  // Find last separator
  std::size_t last_index = path.find_last_of(G_DIR_SEPARATOR_S);
  if (last_index != string::npos)
  {
    // Get only the last directory name from path (+ remove slash)
    name = path.substr(last_index + 1);
    // Remove dot if present (=hidden dir)
    size_t dot_index = name.find_first_of('.');
    if (dot_index == 0)
    {
      // Remove dot at start
      name = name.substr(1);
    }
  }
  return name;
}

/**
 * \brief Read data from file and returns it.
 * \param[in] file_path File location to be read
 * \throws runtime_error when file could not be opened
 * \return Data from file
 */
vector<string> Helper::read_file_lines(const string& file_path)
{
  vector<string> output;
  output.reserve(50);
  std::ifstream myfile(file_path);
  if (myfile.is_open())
  {
    string line;
    line.reserve(100);
    while (std::getline(myfile, line))
    {
      output.emplace_back(line);
    }
    myfile.close();
  }
  else
  {
    std::cerr << "Error: Couldn't open file during read_file_lines(). Trying to read from file: " << file_path << std::endl;
    throw std::runtime_error("Could not open file!");
  }
  return output;
}

/**
 * \brief Get the lines of a registry file, using the in-memory cache.
 * Every call stats the file and compares mtime + size against the cached entry; the cached
 * snapshot is only served while the file is unchanged on disk, otherwise it is re-read. This
 * keeps the cache correct even when the registry is rewritten outside WineGUI. The returned
 * shared_ptr is a stable snapshot, so a caller can keep iterating even if the cache entry is
 * invalidated or replaced concurrently.
 * \param[in] file_path File location of the registry file
 * \return Shared pointer to the (cached) file lines, or nullptr when the file could not be opened
 */
std::shared_ptr<const vector<string>> Helper::get_reg_file_lines(const string& file_path)
{
  std::lock_guard<std::mutex> lock(reg_file_cache_mutex);
  struct stat file_stat;
  if (stat(file_path.c_str(), &file_stat) != 0)
  {
    // File is gone (or unreadable); drop any stale entry and let the caller emit its own error
    reg_file_cache.erase(file_path);
    return nullptr;
  }
  auto it = reg_file_cache.find(file_path);
  if (it != reg_file_cache.end() && it->second.mtime.tv_sec == file_stat.st_mtim.tv_sec && it->second.mtime.tv_nsec == file_stat.st_mtim.tv_nsec &&
      it->second.size == file_stat.st_size)
  {
    return it->second.lines;
  }

  std::ifstream reg_file(file_path);
  if (!reg_file.is_open())
  {
    // Let the caller emit its own (function-specific) error and throw
    reg_file_cache.erase(file_path);
    return nullptr;
  }
  auto lines = std::make_shared<vector<string>>();
  lines->reserve(50);
  string line;
  line.reserve(128);
  while (std::getline(reg_file, line))
  {
    lines->emplace_back(line);
  }
  reg_file.close();
  auto cached = std::shared_ptr<const vector<string>>(std::move(lines));
  reg_file_cache[file_path] = RegFileCacheEntry{file_stat.st_mtim, file_stat.st_size, cached};
  return cached;
}

/**
 * \brief Clear the whole in-memory registry file cache.
 * Called at the start & end of every bottle refresh so the cache is empty at rest and
 * every refresh re-reads the registry files fresh from disk.
 */
void Helper::invalidate_reg_cache()
{
  std::lock_guard<std::mutex> lock(reg_file_cache_mutex);
  reg_file_cache.clear();
}

/**
 * \brief Invalidate the cached registry files (user.reg & system.reg) for a single bottle prefix.
 * Call this right after mutating a bottle's registry so a subsequent read cannot serve the
 * pre-write value.
 * \param[in] prefix_path Bottle prefix whose registry files should be dropped from the cache
 */
void Helper::invalidate_reg_cache(const string& prefix_path)
{
  std::lock_guard<std::mutex> lock(reg_file_cache_mutex);
  reg_file_cache.erase(Glib::build_filename(prefix_path, UserReg));
  reg_file_cache.erase(Glib::build_filename(prefix_path, SystemReg));
}

/**
 * \brief Split string by delimiter
 * \param[in] s         String to be splitted
 * \param[in] delimiter Delimiter character
 * \return Array/vector of strings
 */
vector<string> Helper::split(const string& s, const char delimiter)
{
  size_t start = 0;
  size_t end = s.find_first_of(delimiter);
  vector<string> output;
  output.reserve(3);
  while (end <= string::npos)
  {
    output.emplace_back(s.substr(start, end - start));
    if (end == string::npos)
      break;
    start = end + 1;
    end = s.find_first_of(delimiter, start);
  }
  return output;
}

/**
 * \brief Parse an escaped Wine registry key data back into an UTF-8 string
 * The code is adopted from the parse_strW() method:
 * https://source.winehq.org/git/wine.git/blob/refs/heads/master:/server/unicode.c#l101
 *
 * \param[in] src Key data to be unescaped
 * \return UTF-8 string
 */
string Helper::unescape_reg_key_data(const string& src)
{
  auto to_hex = [](char ch) -> char { return std::isdigit(ch) ? ch - '0' : std::tolower(ch) - 'a' + 10; };

  auto wchar_to_utf8 = [](wchar_t wc) -> string
  {
    string s;
    if (0 <= wc && wc <= 0x7f)
    {
      s += (char)wc;
    }
    else if (0x80 <= wc && wc <= 0x7ff)
    {
      s += (0xc0 | (wc >> 6));
      s += (0x80 | (wc & 0x3f));
    }
    else if (0x800 <= wc && wc <= 0xffff)
    {
      s += (0xe0 | (wc >> 12));
      s += (0x80 | ((wc >> 6) & 0x3f));
      s += (0x80 | (wc & 0x3f));
    }
    else if (0x10000 <= wc && wc <= 0x1fffff)
    {
      s += (0xf0 | (wc >> 18));
      s += (0x80 | ((wc >> 12) & 0x3f));
      s += (0x80 | ((wc >> 6) & 0x3f));
      s += (0x80 | (wc & 0x3f));
    }
    else if (0x200000 <= wc && wc <= 0x3ffffff)
    {
      s += (0xf8 | (wc >> 24));
      s += (0x80 | ((wc >> 18) & 0x3f));
      s += (0x80 | ((wc >> 12) & 0x3f));
      s += (0x80 | ((wc >> 6) & 0x3f));
      s += (0x80 | (wc & 0x3f));
    }
    else if (0x4000000 <= wc && wc <= 0x7fffffff)
    {
      s += (0xfc | (wc >> 30));
      s += (0x80 | ((wc >> 24) & 0x3f));
      s += (0x80 | ((wc >> 18) & 0x3f));
      s += (0x80 | ((wc >> 12) & 0x3f));
      s += (0x80 | ((wc >> 6) & 0x3f));
      s += (0x80 | (wc & 0x3f));
    }
    return s;
  };

  string dest;
  dest.reserve(src.length());

  const char* p = src.c_str();
  while (*p)
  {
    if (*p == '\\')
    {
      p++;
      if (!*p)
        break;

      switch (*p)
      {
      case 'a':
        dest += '\a';
        p++;
        continue;
      case 'b':
        dest += '\b';
        p++;
        continue;
      case 'e':
        dest += '\e';
        p++;
        continue;
      case 'f':
        dest += '\f';
        p++;
        continue;
      case 'n':
        dest += '\n';
        p++;
        continue;
      case 'r':
        dest += '\r';
        p++;
        continue;
      case 't':
        dest += '\t';
        p++;
        continue;
      case 'v':
        dest += '\v';
        p++;
        continue;

      // hex escape
      case 'x':
        p++;
        if (!std::isxdigit(*p))
          dest += 'x';
        else
        {
          wchar_t wch = to_hex(*p++);
          if (std::isxdigit(*p))
            wch = (wch * 16) + to_hex(*p++);
          if (std::isxdigit(*p))
            wch = (wch * 16) + to_hex(*p++);
          if (std::isxdigit(*p))
            wch = (wch * 16) + to_hex(*p++);
          dest += wchar_to_utf8(wch);
        }
        continue;

      // octal escape
      case '0':
      case '1':
      case '2':
      case '3':
      case '4':
      case '5':
      case '6':
      case '7':
      {
        wchar_t wch = *p++ - '0';
        if (*p >= '0' && *p <= '7')
          wch = (wch * 8) + (*p++ - '0');
        if (*p >= '0' && *p <= '7')
          wch = (wch * 8) + (*p++ - '0');
        dest += wchar_to_utf8(wch);
        continue;
      }
      }
      // unrecognized escape: fall through to normal char handling
    }

    dest += *p++;
  }
  return dest;
}

/**
 * Convert string (chars) to hex
 * \param[in] str Source string
 * \param[in] capital Captical hex values? (default: false, so lower cases)
 * \return Hex numbers of the string
 */
string Helper::string2hex(const string& str, bool capital)
{
  string hexstr;
  hexstr.resize(str.size() * 2);
  const size_t a = capital ? 'A' - 1 : 'a' - 1;
  for (size_t i = 0, c = str[0] & 0xFF; i < hexstr.size(); c = str[i / 2] & 0xFF)
  {
    hexstr[i++] = c > 0x9F ? (c / 16 - 9) | a : c / 16 | '0';
    hexstr[i++] = (c & 0xF) > 9 ? (c % 16 - 9) | a : c % 16 | '0';
  }
  return hexstr;
}

/**
 * \brief Convert hex to string (chars)
 * \return string (chars) of the hex string
 */
string Helper::hex2string(const string& hexstr)
{
  string str;
  str.resize((hexstr.size() + 1) / 2);
  for (size_t i = 0, j = 0; i < str.size(); i++, j++)
  {
    str[i] = ((hexstr[j] & '@') ? hexstr[j] + 9 : hexstr[j]) << 4, j++;
    str[i] |= ((hexstr[j] & '@') ? hexstr[j] + 9 : hexstr[j]) & 0xF;
  }
  return str;
}
