/**
 * Copyright (c) 2019-2026 WineGUI
 *
 * \file    bottle_manager.cc
 * \brief   The controller controls it all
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
#include "bottle_manager.h"
#include "bottle_config_file.h"
#include "bottle_item.h"
#include "custom_machines.h"
#include "general_config_file.h"
#include "helper.h"
#include "main_window.h"
#include "signal_controller.h"
#include "umu_launcher_manager.h"
#include "wine_defaults.h"
#include <algorithm>
#include <filesystem>
#include <fstream>

#include <stdexcept>

namespace
{
  // Machine folders are direct children of the configured storage directory.
  std::string new_machine_path(const std::string& storage, const Glib::ustring& folder)
  {
    if (!std::filesystem::path(storage).is_absolute())
      throw std::runtime_error("Choose a valid storage folder in Preferences.");
    const auto& name = folder.raw();
    if (name.find_first_not_of(" \t\n\r") == string::npos || name == "." || name == ".." || name.contains('/'))
      throw std::runtime_error("Enter a folder name without a path.");
    const auto path = std::filesystem::path(storage) / name;
    if (std::filesystem::exists(std::filesystem::symlink_status(path)))
      throw std::runtime_error("This folder already exists. Choose another folder name.");
    return path.string();
  }

  void prepare_geproton_support(const std::string& wine_bin_path)
  {
    if (!Helper::is_geproton_runner(wine_bin_path) || UmuLauncherManager::is_ready())
      return;
    try
    {
      UmuLauncherManager::ensure_installed();
    }
    catch (const std::exception& error)
    {
      std::cerr << "ERROR: Could not prepare the managed GE-Proton launcher: " << error.what() << std::endl;
      throw std::runtime_error(UmuLauncherManager::user_error_message());
    }
  }

  std::filesystem::path geproton_runtime_marker(const std::string& wine_prefix)
  {
    return std::filesystem::path(wine_prefix) / ".winegui-geproton-runtime-ready";
  }

  bool geproton_runtime_is_prepared(const std::string& wine_prefix, const std::string& wine_bin_path)
  {
    if (!Helper::is_geproton_runner(wine_bin_path))
      return true;
    // Do not attempt managed runtime preparation for a legacy/manual win32 GE-Proton
    // configuration. The execution helper reports the unsupported combination instead.
    if (Helper::is_wine_prefix_initialized(wine_prefix) && Helper::get_windows_bitness(wine_prefix) == BottleTypes::Bit::win32)
      return true;
    std::ifstream marker(geproton_runtime_marker(wine_prefix));
    std::string recorded_root;
    std::getline(marker, recorded_root);
    return Helper::find_geproton_root(wine_bin_path) == recorded_root;
  }

  void prepare_geproton_runtime(const std::string& wine_prefix,
                                const std::string& wine_bin_path,
                                int debug_log_level,
                                const std::vector<std::pair<std::string, std::string>>& env_vars,
                                Glib::Dispatcher* finish_dispatcher = nullptr)
  {
    try
    {
      if (!geproton_runtime_is_prepared(wine_prefix, wine_bin_path))
      {
        prepare_geproton_support(wine_bin_path);
        int exit_code = 0;
        const std::string output =
            Helper::run_program_under_wine(false, wine_prefix, debug_log_level, "\"\"", "", env_vars, false, true, wine_bin_path, &exit_code);
        if (exit_code != 0 && !Helper::is_wine_prefix_initialized(wine_prefix))
        {
          std::cerr << "ERROR: GE-Proton first-use runtime preparation failed with exit code " << exit_code << ": " << output << std::endl;
          throw std::runtime_error(UmuLauncherManager::user_error_message());
        }
        std::ofstream marker(geproton_runtime_marker(wine_prefix), std::ios::trunc);
        marker << Helper::find_geproton_root(wine_bin_path).value() << '\n';
        if (!marker.good())
          std::cerr << "WARN: Could not record completed GE-Proton runtime preparation for " << wine_prefix << std::endl;
      }
    }
    catch (...)
    {
      if (finish_dispatcher != nullptr)
        finish_dispatcher->emit();
      throw;
    }
    if (finish_dispatcher != nullptr)
      finish_dispatcher->emit();
  }
} // namespace

/*************************************************************
 * Public member functions                                   *
 *************************************************************/

/**
 * \brief Constructor
 * \param main_window Address to the main Window
 */
BottleManager::BottleManager(MainWindow& main_window)
    : error_message_mutex_(),
      output_loging_mutex_(),
      error_message_winetricks_mutex_(),
      error_message_gpu_test_mutex_(),
      main_window_(main_window),
      active_bottle_(nullptr),
      is_wine64_bit_(false),
      is_logging_stderr_(true),
      error_message_(),
      error_message_winetricks_(),
      error_message_gpu_test_(),
      error_message_thread_()
{
  // Connect internal dispatcher(s)
  update_bottles_dispatcher_.connect(sigc::bind(sigc::mem_fun(*this, &BottleManager::update_config_and_bottles), "", false));
  write_log_dispatcher_.connect(sigc::mem_fun(*this, &BottleManager::write_log_to_file));
  error_message_winetricks_dispatcher_.connect(sigc::mem_fun(*this, &BottleManager::on_error_winetricks));
  winetricks_finished_dispatcher_.connect(sigc::mem_fun(*this, &BottleManager::on_winetricks_ready));
  error_message_gpu_test_dispatcher_.connect(sigc::mem_fun(*this, &BottleManager::on_error_gpu_test));
  error_message_thread_dispatcher_.connect(sigc::mem_fun(*this, &BottleManager::on_error_thread));
}

/**
 * \brief Destructor
 */
BottleManager::~BottleManager()
{
  // Avoid zombie thread
  this->cleanup_install_update_winetricks_thread();
}

/**
 * \brief Prepare method, called during initial start-up of the app
 */
void BottleManager::prepare()
{
  // Install or self-update winetricks if not yet present within a thread (async),
  // Winetricks script is used by WineGUI.
  if (!Helper::file_exists(Helper::get_winetricks_location()))
  {
    install_or_update_winetricks_thread(true);
  }
  else
  {
    install_or_update_winetricks_thread(false);
  }

  // Start the initial read from disk to fetch the bottles & update GUI
  // "" - during startup (no bottle name to select)
  // true - during startup
  // TODO: Run in separate thread, thus not blocking the main thread
  update_config_and_bottles("", true);
}

/**
 * \brief Write debugging logging to file handler
 */
void BottleManager::write_log_to_file()
{
  std::lock_guard<std::mutex> lock(error_message_mutex_);
  char last_char = output_logging_.back();
  // Needs new line at end of string?
  if (last_char != '\n')
  {
    output_logging_ += '\n';
  }
  Helper::write_to_log_file(logging_bottle_prefix_, output_logging_);
}

/**
 * \brief Helper method for cleaning the winetricks thread.
 */
void BottleManager::cleanup_install_update_winetricks_thread()
{
  if (thread_install_update_winetricks_ && thread_install_update_winetricks_->joinable())
  {
    thread_install_update_winetricks_->join();
    thread_install_update_winetricks_.reset();
  }
}

void BottleManager::on_winetricks_ready()
{
  cleanup_install_update_winetricks_thread();
  for (const auto& prefix : deferred_winetricks_shortcuts_)
  {
    if (!Helper::is_wine_prefix_initialized(prefix))
      continue;
    const auto [config, apps] = BottleConfigFile::read_config_file(prefix);
    if (!Helper::refresh_managed_shortcuts(config.name, prefix, config, apps, prefix).empty())
      main_window_.show_error_message("Could not update the Winetricks shortcut for " + config.name + ". Recreate the shortcut.");
  }
  deferred_winetricks_shortcuts_.clear();
}

/**
 * \brief Show error winetricks error messages to the main window
 */
void BottleManager::on_error_winetricks()
{
  deferred_winetricks_shortcuts_.clear();
  this->cleanup_install_update_winetricks_thread();

  {
    std::lock_guard<std::mutex> lock(error_message_winetricks_mutex_);
    main_window_.show_error_message(error_message_winetricks_);
  }
}

/**
 * \brief Show the DXVK GPU test failure message (incl. the test output) to the main window
 */
void BottleManager::on_error_gpu_test()
{
  std::lock_guard<std::mutex> lock(error_message_gpu_test_mutex_);
  main_window_.show_error_message(error_message_gpu_test_);
}

/**
 * \brief Show the failure message of a detached worker thread to the main window
 */
void BottleManager::on_error_thread()
{
  std::lock_guard<std::mutex> lock(error_message_thread_mutex_);
  main_window_.show_error_message(error_message_thread_);
}

/**
 * \brief Install or self-update Winetricks within a thread.
 * \param install True to install/update winetricks, false to self-update
 */
void BottleManager::install_or_update_winetricks_thread(bool install)
{
  if (thread_install_update_winetricks_ == nullptr)
  {
    // Start the update winetricks thread
    thread_install_update_winetricks_ = std::make_unique<std::thread>(
        [this, install]
        {
          try
          {
            if (install)
            {
              Helper::install_or_update_winetricks();
            }
            else
            {
              Helper::self_update_winetricks();
            }
          }
          catch (const std::invalid_argument& msg)
          {
            std::cout << "WARN: " << msg.what() << std::endl;
          }
          // Catch every standard exception, not just std::runtime_error: an exception escaping this
          // thread function would terminate WineGUI instead of failing the operation
          catch (const std::exception& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_winetricks_mutex_);
              error_message_winetricks_ = error.what();
            }
            this->error_message_winetricks_dispatcher_.emit();
            return; // Stop thread prematurely
          }
          this->winetricks_finished_dispatcher_.emit(); // Clean-up the thread pointer
        });
  }
}

/**
 * \brief Update WineGUI Config and update bottles by reading the Wine Bottles from disk and update GUI
 * \param select_prefix Select a new machine by its full path across storage locations.
 * \param is_startup Set to true if this function is called during start-up, otherwise false
 */
void BottleManager::update_config_and_bottles(const Glib::ustring& select_prefix, bool is_startup)
{
  // Registry files are cached in-memory only for the duration of this enumeration pass, to avoid
  // re-reading the same user.reg/system.reg from disk many times per bottle. Clear the cache at the
  // start so every refresh reads fresh from disk, and again on exit (all return paths) so the cache
  // is empty at rest and never serves data that changed on disk afterwards (also from outside WineGUI).
  Helper::invalidate_reg_cache();
  struct RegCacheGuard
  {
    ~RegCacheGuard()
    {
      Helper::invalidate_reg_cache();
    }
  } reg_cache_guard;

  // Read general & save config in bottle manager
  GeneralConfigData config_data = load_and_save_general_config();
  // Set/update main window with the latest general config data
  main_window_.set_general_config(config_data);

  const auto previous = !is_startup && active_bottle_ ? active_bottle_->identity() : MachineIdentity{};

  // Clear references before destroying the rows, including on a failed refresh.
  if (!bottles_.empty())
  {
    reset_active_bottle.emit();
    active_bottle_ = nullptr;
    bottles_.clear();
    main_window_.set_wine_bottles(bottles_);
  }

  // Get the bottle directories
  std::vector<string> bottle_dirs;
  try
  {
    Helper::prepare_machine_storage(bottle_location_);
    bottle_dirs = Helper::get_bottles_paths(bottle_location_, is_display_default_wine_machine_);
  }
  catch (const std::exception& error)
  {
    main_window_.show_error_message(Glib::ustring(error.what()) + "\n\nChoose a valid storage folder in Preferences.");
  }
  try
  {
    CustomMachines().append_available(bottle_dirs);
  }
  catch (const std::exception& error)
  {
    main_window_.show_error_message(error.what());
  }

  if (bottle_dirs.size() > 0)
  {
    try
    {
      // Create wine bottles from bottle directories and wine version
      bottles_ = create_wine_bottles(bottle_dirs);
    }
    catch (const std::runtime_error& error)
    {
      main_window_.show_error_message(error.what());
      return; // stop
    }

    if (!bottles_.empty())
    {
      // Update main Window
      main_window_.set_wine_bottles(bottles_);

      // Never restore by index. Inserts, removals and renames all change row positions.
      auto selected = bottles_.end();
      if (!select_prefix.empty())
        selected = std::ranges::find_if(bottles_, [&](const BottleItem& item) { return item.wine_location() == select_prefix.raw(); });
      else if (!previous.prefix.empty())
      {
        selected = std::ranges::find_if(bottles_, [&](const BottleItem& item) { return item.identity() == previous; });
        if (selected == bottles_.end() && !previous.machine_id.empty())
          selected = std::ranges::find_if(bottles_, [&](const BottleItem& item) { return item.library.machine_id == previous.machine_id; });
      }
      main_window_.select_row_bottle(selected == bottles_.end() ? bottles_.front() : *selected);
    }
    else
    {
      main_window_.show_error_message("Could not create an overview of Windows Machines. Empty list.");

      // Send reset signal to reset the active bottle to NULL
      reset_active_bottle.emit();
      // Reset locally
      active_bottle_ = nullptr;
    }
  }
  else
  {
    // Send reset signal to reset the active bottle to NULL
    reset_active_bottle.emit();
    // Reset locally
    active_bottle_ = nullptr;
  }
}

/**
 * \brief Create a new Wine Bottle (runs in thread!)
 * \param[in] caller                      - Signal Dispatcher pointer, in order to signal back events
 * \param[in] name                        - Bottle Name
 * \param[in] windows_version             - Windows OS version
 * \param[in] bit                         - Windows Bit (32/64-bit)
 * \param[in] storage                     - Parent directory for this machine
 * \param[in] virtual_desktop_resolution  - Virtual desktop resolution (empty if disabled)
 * \param[in] disable_gecko_mono          - Disable Gecko/Mono install
 * \param[in] cpu_core_limit             - Logical CPU limit for application launches (zero for unlimited)
 * \param[in] audio                       - Audio Driver type
 * \param[in] wine_bin_path               - Wine binary directory of the selected Wine runner (empty = system Wine)
 */
void BottleManager::new_bottle(SignalController* caller,
                               const Glib::ustring& name,
                               const std::string& storage,
                               BottleTypes::Windows windows_version,
                               BottleTypes::Bit bit,
                               const Glib::ustring& virtual_desktop_resolution,
                               bool disable_gecko_mono,
                               int cpu_core_limit,
                               BottleTypes::AudioDriver audio,
                               const Glib::ustring& wine_bin_path)
{
  try
  {
    const auto prefix_path = new_machine_path(storage, name);
    const bool custom = storage != bottle_location_;
    if (custom)
    {
      // Never create a missing mount or put a machine inside another prefix.
      auto parent = std::filesystem::canonical(storage);
      while (parent != parent.root_path())
      {
        if (Helper::is_wine_prefix_initialized(parent.string()))
          throw std::runtime_error("Choose a storage location outside existing Wine machines.");
        parent = parent.parent_path();
      }
    }
    if (wine_bin_path.empty())
    {
      if (Helper::determine_wine_executable() == -1)
        throw std::runtime_error("Could not find Wine. Install Wine and try again.");
    }
    else if (Helper::is_geproton_runner(wine_bin_path))
      prepare_geproton_support(wine_bin_path);
    else if (!Helper::file_exists(Helper::get_wine_executable_location(false, wine_bin_path)))
      throw std::runtime_error("Could not find the selected Wine runner. Check that it is still installed.");

    Helper::initialize_machine_folder(
        prefix_path,
        [&]
        {
          Helper::create_wine_bottle(false, prefix_path, bit, disable_gecko_mono, wine_bin_path);
          if (bit == BottleTypes::Bit::win64 && Helper::is_geproton_runner(wine_bin_path))
          {
            std::ofstream marker(geproton_runtime_marker(prefix_path), std::ios::trunc);
            marker << Helper::find_geproton_root(wine_bin_path).value() << '\n';
          }

          Helper::set_windows_version(prefix_path, windows_version, false, wine_bin_path, bit);
          if (!virtual_desktop_resolution.empty())
            Helper::set_virtual_desktop(prefix_path, virtual_desktop_resolution, false, wine_bin_path, bit);
          if (audio != WineDefaults::AudioDriver)
            Helper::set_audio_driver(prefix_path, audio, false, wine_bin_path, bit);

          auto config = BottleConfigFile::get_default_config(prefix_path);
          config.name = name;
          config.cpu_core_limit = cpu_core_limit;
          config.wine_bin_path = wine_bin_path;
          if (!BottleConfigFile::write_config_file(prefix_path, config, {}))
            throw std::runtime_error("Could not save the machine configuration.");
          if (custom)
            CustomMachines().save({config.library.machine_id, prefix_path});
        },
        wine_bin_path.raw(), bit);

    Helper::wait_until_wineserver_is_terminated(prefix_path, wine_bin_path, Helper::WineServerTimeout, bit);
  }
  catch (const std::exception& error)
  {
    {
      std::lock_guard<std::mutex> lock(error_message_mutex_);
      error_message_ = error.what();
    }
    caller->signal_error_message_during_create();
    return;
  }
  caller->signal_bottle_created();
}

/**
 * \brief Update existing Wine bottle (runs in thread)
 * \param[in] caller                      Signal Dispatcher pointer, in order to signal back events
 * \param[in] name                        Bottle Name
 * \param[in] folder_name                 Bottle Folder Name
 * \param[in] description                 Description text
 * \param[in] windows_version             Windows OS version
 * \param[in] virtual_desktop_resolution  Virtual desktop resolution (empty if disabled)
 * \param[in] audio                       Audio Driver type
 * \param[in] is_debug_logging            Enable/disable debug logging to disk
 * \param[in] debug_log_level             Bottle Debug Log Level
 * \param[in] enable_dxvk_hud             Enable/disable the DXVK HUD overlay (DXVK_HUD environment variable)
 * \param[in] enable_gallium_hud          Enable/disable the Mesa Gallium HUD overlay (GALLIUM_HUD environment variable)
 * \param[in] enable_mangohud             Enable/disable the MangoHud overlay (MANGOHUD environment variable)
 */
void BottleManager::update_bottle(SignalController* caller,
                                  const MachineIdentity& target,
                                  const Glib::ustring& name,
                                  const Glib::ustring& folder_name,
                                  const Glib::ustring& wine_bin_path,
                                  const Glib::ustring& description,
                                  BottleTypes::Windows windows_version,
                                  const Glib::ustring& virtual_desktop_resolution,
                                  BottleTypes::AudioDriver audio,
                                  bool is_debug_logging,
                                  int debug_log_level,
                                  bool enable_dxvk_hud,
                                  bool enable_gallium_hud,
                                  bool enable_mangohud,
                                  bool use_wine64,
                                  int cpu_core_limit)
{
  try
  {
    if (!target.prefix.empty())
    {
      const auto verify_target = [&target]()
      {
        if (!BottleConfigFile::matches_machine(target))
          throw std::runtime_error("The original machine is no longer available. Refresh and reopen Edit Machine.");
      };
      verify_target();
      const string& prefix_path = target.prefix;
      string final_prefix_path = prefix_path;

      bool need_update_bottle_config_file = false;
      BottleConfigData bottle_config;
      std::map<int, ApplicationData> app_list; // App list is never dirty, so no need to check
      std::tie(bottle_config, app_list) = BottleConfigFile::read_config_file(prefix_path);
      if (!bottle_config.load_error.empty())
        throw std::runtime_error(bottle_config.load_error);
      if (bottle_config.library.machine_id != target.machine_id)
        throw std::runtime_error("The machine changed while saving. Refresh and reopen Edit Machine.");
      const BottleConfigData previous_config = bottle_config;
      const string old_bottle_name = previous_config.name;
      const auto previous_windows = std::get<1>(Helper::get_bottle_status_and_windows_version(prefix_path));
      const string previous_desktop = Helper::get_virtual_desktop(prefix_path);
      const auto previous_audio = Helper::get_audio_driver(prefix_path);
      const bool folder_name_changed = Helper::get_folder_name(prefix_path).compare(folder_name) != 0;
      const bool custom = folder_name_changed && CustomMachines().contains(target);
      const auto storage = custom ? std::filesystem::path(prefix_path).parent_path().string() : bottle_location_;
      const string new_prefix_path = folder_name_changed ? new_machine_path(storage, folder_name) : prefix_path;
      const bool runner_changed = previous_config.wine_bin_path != wine_bin_path.raw() || previous_config.use_wine64 != use_wine64;
      const bool prefix_mutation_requested = runner_changed || previous_windows != windows_version ||
                                             previous_desktop.compare(virtual_desktop_resolution) != 0 || previous_audio != audio ||
                                             folder_name_changed;
      if (prefix_mutation_requested && Helper::has_running_wine_application(prefix_path))
      {
        {
          std::lock_guard<std::mutex> lock(error_message_mutex_);
          error_message_ =
              "This machine is currently running. Close its applications before changing Wine runner, Windows, audio, virtual desktop, or folder "
              "settings.";
        }
        caller->signal_error_message_during_update();
        return;
      }
      try
      {
        // Validate the requested installation before saving configuration or changing the prefix.
        if (prefix_mutation_requested)
          Helper::build_runner_environment(use_wine64, wine_bin_path, Helper::get_windows_bitness(prefix_path));
        if (runner_changed && Helper::is_geproton_runner(previous_config.wine_bin_path) && Helper::has_running_wine_application(prefix_path, true))
          throw std::runtime_error("Close this bottle's Proton processes before changing its runner.");
        if (runner_changed && Helper::has_running_wine_application(prefix_path, true) &&
            Helper::wait_until_wineserver_is_terminated(prefix_path, previous_config.wine_bin_path) != WineServerWaitResult::Exited)
          throw std::runtime_error(
              "The previous Wine installation is still running or could not be checked. Close this bottle's Wine processes before "
              "changing its runner.");
      }
      catch (const std::exception& error)
      {
        {
          std::lock_guard<std::mutex> lock(error_message_mutex_);
          error_message_ = error.what();
        }
        caller->signal_error_message_during_update();
        return;
      }
      if (previous_config.name.compare(name) != 0)
      {
        bottle_config.name = name;
        need_update_bottle_config_file = true;
      }
      if (previous_config.description.compare(description) != 0)
      {
        bottle_config.description = description;
        need_update_bottle_config_file = true;
      }
      if (previous_config.wine_bin_path.compare(wine_bin_path) != 0)
      {
        bottle_config.wine_bin_path = wine_bin_path;
        need_update_bottle_config_file = true;
      }
      if (previous_config.logging_enabled != is_debug_logging)
      {
        bottle_config.logging_enabled = is_debug_logging;
        need_update_bottle_config_file = true;
      }
      if (previous_config.use_wine64 != use_wine64)
      {
        bottle_config.use_wine64 = use_wine64;
        need_update_bottle_config_file = true;
      }
      if (previous_config.cpu_core_limit != cpu_core_limit)
      {
        bottle_config.cpu_core_limit = std::max(0, cpu_core_limit);
        need_update_bottle_config_file = true;
      }
      if (previous_config.debug_log_level != debug_log_level)
      {
        bottle_config.debug_log_level = debug_log_level;
        need_update_bottle_config_file = true;
      }

      // Add or remove the HUD overlay environment variables, keeping any custom value the user already set
      auto sync_hud_env_var =
          [&bottle_config, &need_update_bottle_config_file](const std::string& key, bool enabled, const std::string& default_value)
      {
        auto it = std::find_if(bottle_config.env_vars.begin(), bottle_config.env_vars.end(), [&key](const auto& pair) { return pair.first == key; });
        if (enabled && it == bottle_config.env_vars.end())
        {
          bottle_config.env_vars.emplace_back(key, default_value);
          need_update_bottle_config_file = true;
        }
        else if (!enabled && it != bottle_config.env_vars.end())
        {
          bottle_config.env_vars.erase(it);
          need_update_bottle_config_file = true;
        }
      };
      sync_hud_env_var("DXVK_HUD", enable_dxvk_hud, "devinfo,fps");
      sync_hud_env_var("GALLIUM_HUD", enable_gallium_hud, "fps,GPU-load,VRAM-usage,draw-calls");
      sync_hud_env_var("MANGOHUD", enable_mangohud, "1");

      // The runner checks above can wait for wineserver. Recheck before writing.
      verify_target();
      if (need_update_bottle_config_file)
      {
        if (!BottleConfigFile::write_config_file(prefix_path, bottle_config, app_list))
        {
          {
            std::lock_guard<std::mutex> lock(error_message_mutex_);
            error_message_ = "WineGUI could not update the machine configuration file.";
          }
          caller->signal_error_message_during_update();
          return;
        }
      }

      if (previous_windows != windows_version)
      {
        try
        {
          Helper::set_windows_version(prefix_path, windows_version, use_wine64, wine_bin_path);
        }
        catch (const std::runtime_error& error)
        {
          {
            std::lock_guard<std::mutex> lock(error_message_mutex_);
            error_message_ = ("Something went wrong during setting another Windows version.\n" + Glib::ustring(error.what()));
          }
          caller->signal_error_message_during_update();
          return; // Stop thread prematurely
        }
      }

      if (previous_desktop.compare(virtual_desktop_resolution) != 0)
      {
        if (!virtual_desktop_resolution.empty())
        {
          try
          {
            Helper::set_virtual_desktop(prefix_path, virtual_desktop_resolution, use_wine64, wine_bin_path);
          }
          catch (const std::runtime_error& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex_);
              error_message_ = ("Something went wrong during enabling virtual desktop mode.\n" + Glib::ustring(error.what()));
            }
            caller->signal_error_message_during_update();
            return; // Stop thread prematurely
          }
        }
        else
        {
          try
          {
            Helper::disable_virtual_desktop(prefix_path, use_wine64, wine_bin_path);
          }
          catch (const std::runtime_error& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex_);
              error_message_ = ("Something went wrong during disabling virtual desktop mode.\n" + Glib::ustring(error.what()));
            }
            caller->signal_error_message_during_update();
            return; // Stop thread prematurely
          }
        }
      }
      if (previous_audio != audio)
      {
        try
        {
          Helper::set_audio_driver(prefix_path, audio, use_wine64, wine_bin_path);
        }
        catch (const std::runtime_error& error)
        {
          {
            std::lock_guard<std::mutex> lock(error_message_mutex_);
            error_message_ = ("Something went wrong during setting another audio driver.\n" + Glib::ustring(error.what()));
          }
          caller->signal_error_message_during_update();
          return; // Stop thread prematurely
        }
      }

      // LAST but not least, rename Wine bottle folder
      // Do this after the wait on wineserver, since otherwise renaming may break the Wine installation during update
      if (folder_name_changed)
      {
        const WineServerWaitResult wait_result = Helper::wait_until_wineserver_is_terminated(prefix_path, wine_bin_path);
        if (wait_result != WineServerWaitResult::Exited)
        {
          {
            std::lock_guard<std::mutex> lock(error_message_mutex_);
            error_message_ = wait_result == WineServerWaitResult::TimedOut
                                 ? "The machine did not become idle in time. Close its applications before renaming the folder."
                                 : "WineGUI could not verify that the machine is idle before renaming the folder.";
          }
          caller->signal_error_message_during_update();
          return;
        }
        verify_target();
        Helper::rename_wine_bottle_folder(prefix_path, new_prefix_path);
        final_prefix_path = new_prefix_path;
        try
        {
          if (custom)
            CustomMachines().save({target.machine_id, final_prefix_path});
        }
        catch (...)
        {
          Helper::rename_wine_bottle_folder(final_prefix_path, prefix_path);
          throw;
        }
        // Persist the new commands before the next refresh looks up the application IDs.
        if (Helper::rebase_application_commands(app_list, prefix_path, final_prefix_path) &&
            !BottleConfigFile::write_config_file(final_prefix_path, bottle_config, app_list))
        {
          Helper::rename_wine_bottle_folder(final_prefix_path, prefix_path);
          if (custom)
            CustomMachines().save(target);
          throw std::runtime_error("Could not save the updated application paths. The original folder name was restored.");
        }
      }

      const vector<string> stale_shortcuts =
          Helper::refresh_managed_shortcuts(old_bottle_name, prefix_path, bottle_config, app_list, final_prefix_path);
      if (!stale_shortcuts.empty())
      {
        string message = "The machine was saved, but WineGUI could not refresh these shortcuts:";
        for (const string& shortcut : stale_shortcuts)
          message += "\n" + shortcut;
        message += "\n\nRecreate those shortcuts manually.";
        {
          std::lock_guard<std::mutex> lock(error_message_mutex_);
          error_message_ = message;
        }
        caller->signal_error_message_during_update();
        return;
      }
    }
    else
    {
      {
        std::lock_guard<std::mutex> lock(error_message_mutex_);
        error_message_ = "No current Windows Machine was set?";
      }
      caller->signal_error_message_during_update();
      return; // Stop thread prematurely
    }
  }
  catch (const std::exception& error)
  {
    {
      std::lock_guard<std::mutex> lock(error_message_mutex_);
      error_message_ = error.what();
    }
    caller->signal_error_message_during_update();
    return;
  }

  // Trigger done signal
  caller->signal_bottle_updated();
}

/**
 * \brief Clone an existing Wine bottle (runs in thread)
 * \param[in] caller                      Signal Dispatcher pointer, in order to signal back events
 * \param[in] name                        New Bottle Name
 * \param[in] folder_name                 New Bottle Folder Name
 * \param[in] description                 New Description text
 */
void BottleManager::clone_bottle(SignalController* caller,
                                 const Glib::ustring& name,
                                 const Glib::ustring& folder_name,
                                 const Glib::ustring& description,
                                 const Glib::ustring& wine_bin_path)
{
  try
  {
    if (!active_bottle_)
      throw std::runtime_error("Select a machine to clone.");
    if (name.raw().find_first_not_of(" \t\n\r") == string::npos)
      throw std::runtime_error("Enter a name for the copy.");

    const string source = active_bottle_->wine_location();
    const bool custom = CustomMachines().contains(active_bottle_->identity());
    const auto storage = custom ? std::filesystem::path(source).parent_path().string() : bottle_location_;
    const string destination = new_machine_path(storage, folder_name);
    Helper::copy_wine_bottle_folder(source, destination,
                                    [&]
                                    {
                                      auto [config, apps] = BottleConfigFile::read_config_file(destination);
                                      if (!config.load_error.empty())
                                        throw std::runtime_error(config.load_error);
                                      // The copy is not complete until its history is independent of the source.
                                      config.library.machine_id = BottleConfigFile::new_id();
                                      config.name = name;
                                      config.description = description;
                                      config.wine_bin_path = wine_bin_path;
                                      Helper::rebase_application_commands(apps, source, destination);
                                      if (!BottleConfigFile::write_config_file(destination, config, apps))
                                        throw std::runtime_error("Could not save the cloned machine configuration.");
                                      if (custom)
                                        CustomMachines().save({config.library.machine_id, destination});
                                    });
    cloned_path_ = destination;
  }
  catch (const std::exception& error)
  {
    {
      std::lock_guard<std::mutex> lock(error_message_mutex_);
      error_message_ = error.what();
    }
    caller->signal_error_message_during_clone();
    return;
  }

  // Trigger done signal
  caller->signal_bottle_cloned();
}

/**
 * \brief Remove the current active Wine bottle
 */
void BottleManager::delete_bottle(Gtk::Window* parent)
{
  if (active_bottle_ != nullptr)
  {
    try
    {
      const auto remove_machine = Helper::prepare_machine_removal(active_bottle_->identity());
      string prefix_path = active_bottle_->wine_location();
      Glib::ustring windows = BottleTypes::to_string(active_bottle_->windows());
      const auto confirm_message = "Delete <b>" + Glib::Markup::escape_text(active_bottle_->name()) + "</b> (" + windows +
                                   ")?\n\nThis permanently deletes the folder <b>" + Glib::Markup::escape_text(prefix_path) +
                                   "</b> and all its files. This cannot be undone.";
      auto dialog = main_window_.show_question_dialog(parent, confirm_message, true);
      dialog->set_destructive_action("Delete Machine");
      dialog->signal_response.connect(
          [this, remove_machine, target = active_bottle_->identity()](DialogWindow::ResponseType result)
          {
            if (result == DialogWindow::ResponseType::YES)
            {
              // The response runs after delete_bottle() has returned.
              try
              {
                remove_machine();
              }
              catch (const std::runtime_error& error)
              {
                main_window_.show_error_message(error.what());
                return;
              }
              try
              {
                CustomMachines().erase(target);
              }
              catch (const std::exception& error)
              {
                main_window_.show_error_message(error.what());
              }
              bottle_removed.emit();
              // Update the config and bottles listing
              this->update_config_and_bottles("", false);
            }
          });
    }
    catch (const std::runtime_error& error)
    {
      main_window_.show_error_message(error.what());
    }
  }
  else
  {
    main_window_.show_error_message("No Windows Machine to remove, empty/no selection.");
  }
}

/**
 * \brief Signal handler when the active bottle changes, update active bottle
 * \param[in] bottle - New bottle
 */
void BottleManager::set_active_bottle(BottleItem* bottle)
{
  active_bottle_ = bottle;
}

/**
 * \brief Get error message (stored from manager thread)
 * \return Return the error message
 */
const Glib::ustring& BottleManager::get_error_message() const
{
  std::lock_guard<std::mutex> lock(error_message_mutex_);
  return error_message_;
}

/**
 * \brief Get the wine binary paths of all bottles (used for the Wine runner in-use check).
 * Call from the GUI thread only.
 * \return List of wine binary paths (may contain empty strings for system-Wine bottles)
 */
std::vector<string> BottleManager::get_bottle_wine_bin_paths() const
{
  std::vector<string> wine_bin_paths;
  wine_bin_paths.reserve(bottles_.size());
  std::transform(bottles_.begin(), bottles_.end(), std::back_inserter(wine_bin_paths),
                 [](const BottleItem& bottle) { return bottle.wine_bin_path(); });
  return wine_bin_paths;
}

/**
 * \brief Run an executable (exe) or MSI file in Wine (using the current active bottle)
 * \param[in] program Path of the program (selected by the user)
 * \param[in] is_msi_file True, if you running a Windows Installer (MSI), otherwise False for EXE
 */
void BottleManager::run_executable(string program, bool is_msi_file = false)
{
  if (is_bottle_not_null())
  {
    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    int cpu_core_limit = Helper::get_effective_cpu_core_limit(active_bottle_->cpu_core_limit());
    string working_directory = Glib::path_get_dirname(program);
    auto complete = main_window_.launch_callback(*active_bottle_, (is_msi_file ? "msi:" : "exe:") + program);
    program = Helper::build_wine_launch_command(program, is_msi_file);
    auto& env_vars = active_bottle_->env_vars();
    bool preparing_geproton = !geproton_runtime_is_prepared(wine_prefix, wine_bin_path);
    if (preparing_geproton)
      main_window_.show_busy_geproton_dialog();

    std::thread t(
        [wine64 = active_bottle_->use_wine64(), cpu_core_limit, wine_bin_path, wine_prefix, debug_log_level, program, working_directory, env_vars,
         complete, logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
         preparation_dispatcher = preparing_geproton ? &finished_geproton_preparation_dispatcher : nullptr]
        {
          // An exception escaping a detached thread function terminates WineGUI, so report it instead
          try
          {
            prepare_geproton_runtime(wine_prefix, wine_bin_path, debug_log_level, env_vars, preparation_dispatcher);
            Helper::launch_program_under_wine(wine64, wine_prefix, debug_log_level, program, working_directory, env_vars, debug_logging,
                                              logging_stderr, wine_bin_path, cpu_core_limit, complete);
          }
          catch (const std::exception& error)
          {
            complete(error.what());
          }
        });
    t.detach();
  }
}

/**
 * \brief Run a program in Wine (using the active selected bottle)
 * \param[in] program Program name you want to run/start
 */
void BottleManager::run_program(string program, const string& key)
{
  if (is_bottle_not_null())
  {
    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    auto winetricks_env_vars = active_bottle_->env_vars();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    int cpu_core_limit = Helper::get_effective_cpu_core_limit(active_bottle_->cpu_core_limit());
    bool preparing_geproton = !geproton_runtime_is_prepared(wine_prefix, wine_bin_path);
    if (preparing_geproton)
      main_window_.show_busy_geproton_dialog();
    auto complete = main_window_.launch_callback(*active_bottle_, key);
    // DXVK GPU test (bundled d3d11-triangle.exe)
    if (program.ends_with("d3d11-triangle.exe"))
    {
      // Run the test executable directly (so without 'start /unix'), meaning Wine waits for the program to exit
      // and we receive the real exit code. Which allows us to inform the user when the GPU test failed (incl. the test output).
      auto env_vars = active_bottle_->env_vars();
      // Use the bundled DXVK + d3dcompiler DLLs, which are located next to the test executable (Wine loads DLLs
      // from the application directory first). The override only applies to this single test process,
      // the bottle content and registry are left untouched.
      // Prepend both, so the same variables defined in the bottle environment variables still take precedence.
      env_vars.insert(env_vars.begin(), {"WINEDLLOVERRIDES", "d3d11,dxgi,d3dcompiler_47=n"});
      // Enable the full DXVK HUD overlay
      env_vars.insert(env_vars.begin(), {"DXVK_HUD", "full"});

      std::thread t(
          [wine64 = active_bottle_->use_wine64(), cpu_core_limit, wine_bin_path, wine_prefix, debug_log_level, program, env_vars, complete,
           logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
           output_logging_mutex = std::ref(output_loging_mutex_), logging_bottle_prefix = std::ref(logging_bottle_prefix_),
           output_logging = std::ref(output_logging_), write_log_dispatcher = &write_log_dispatcher_,
           preparation_dispatcher = preparing_geproton ? &finished_geproton_preparation_dispatcher : nullptr,
           error_message_mutex = std::ref(error_message_gpu_test_mutex_), error_message = std::ref(error_message_gpu_test_),
           error_dispatcher = &error_message_gpu_test_dispatcher_] mutable
          {
            // An exception escaping a detached thread function terminates WineGUI, so report it instead
            try
            {
              prepare_geproton_runtime(wine_prefix, wine_bin_path, debug_log_level, env_vars, preparation_dispatcher);
              if (Helper::is_geproton_runner(wine_bin_path))
                program = Helper::prepare_dxvk_test_for_geproton(program);
              program = "\"" + program + "\"";
              int exit_code = 0;
              string output = Helper::run_program_under_wine(wine64, wine_prefix, debug_log_level, program, "", env_vars, false, logging_stderr,
                                                             wine_bin_path, &exit_code, cpu_core_limit);
              if (exit_code != 0)
              {
                // Only show the last part of the output (the most relevant error lines are at the end)
                string output_tail = (output.size() > 1500) ? "...\n" + output.substr(output.size() - 1500) : output;
                {
                  std::lock_guard<std::mutex> lock(error_message_mutex.get());
                  error_message.get() = "The GPU test (Direct3D 11 triangle) exited with an error.\n\nTest output:\n" + output_tail;
                }
                error_dispatcher->emit();
              }
              if (exit_code == 0)
                complete({});
              if (debug_logging && !output.empty())
              {
                {
                  std::lock_guard<std::mutex> lock(output_logging_mutex);
                  logging_bottle_prefix.get() = wine_prefix;
                  output_logging.get() = output;
                }
                write_log_dispatcher->emit();
              }
            }
            catch (const std::exception& error)
            {
              {
                std::lock_guard<std::mutex> lock(error_message_mutex.get());
                error_message.get() = "The GPU test could not be started.\n\n" + Glib::ustring(error.what());
              }
              error_dispatcher->emit();
            }
          });
      t.detach();
    }
    // For all other programs (except winetricks)
    else if (!program.ends_with("winetricks --gui -q"))
    {
      string working_directory = "";
      program = Helper::build_wine_launch_command(program);
      auto& env_vars = active_bottle_->env_vars();

      std::thread t(
          [wine64 = active_bottle_->use_wine64(), cpu_core_limit, wine_bin_path, wine_prefix, debug_log_level, program, working_directory, env_vars,
           complete, logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
           preparation_dispatcher = preparing_geproton ? &finished_geproton_preparation_dispatcher : nullptr]
          {
            // An exception escaping a detached thread function terminates WineGUI, so report it instead
            try
            {
              prepare_geproton_runtime(wine_prefix, wine_bin_path, debug_log_level, env_vars, preparation_dispatcher);
              Helper::launch_program_under_wine(wine64, wine_prefix, debug_log_level, program, working_directory, env_vars, debug_logging,
                                                logging_stderr, wine_bin_path, cpu_core_limit, complete);
            }
            catch (const std::exception& error)
            {
              complete(error.what());
            }
          });
      t.detach();
    }
    else
    {
      // Winetricks uses UMU's bundled integration for GE-Proton and the WineGUI script for regular Wine.
      program = "winetricks --gui -q";
      std::thread t(
          [wine64 = active_bottle_->use_wine64(), wine_prefix, wine_bin_path, winetricks_env_vars, debug_log_level, program, complete,
           logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
           output_logging_mutex = std::ref(output_loging_mutex_), logging_bottle_prefix = std::ref(logging_bottle_prefix_),
           output_logging = std::ref(output_logging_), write_log_dispatcher = &write_log_dispatcher_,
           preparation_dispatcher = preparing_geproton ? &finished_geproton_preparation_dispatcher : nullptr,
           error_message_mutex = std::ref(error_message_thread_mutex_), error_message = std::ref(error_message_thread_),
           error_dispatcher = &error_message_thread_dispatcher_]
          {
            // An exception escaping a detached thread function terminates WineGUI, so report it instead
            try
            {
              prepare_geproton_runtime(wine_prefix, wine_bin_path, debug_log_level, winetricks_env_vars, preparation_dispatcher);
              string output = Helper::run_program_under_wine(wine64, wine_prefix, debug_log_level, program, "", winetricks_env_vars, true,
                                                             logging_stderr, wine_bin_path);
              complete({});
              if (debug_logging && !output.empty())
              {
                {
                  std::lock_guard<std::mutex> lock(output_logging_mutex);
                  logging_bottle_prefix.get() = wine_prefix;
                  output_logging.get() = output;
                }
                write_log_dispatcher->emit();
              }
            }
            catch (const std::exception& error)
            {
              {
                std::lock_guard<std::mutex> lock(error_message_mutex.get());
                error_message.get() = error.what();
              }
              error_dispatcher->emit();
            }
          });
      t.detach();
    }
  }
}

/**
 * \brief Open the Wine C: drive on the current active bottle
 */
void BottleManager::open_c_drive()
{
  if (is_bottle_not_null())
  {
    if (!Gio::AppInfo::launch_default_for_uri(Glib::filename_to_uri(active_bottle_->wine_c_drive())))
    {
      main_window_.show_error_message("Could not open the C:/ drive.");
    }
  }
}

/**
 * \brief Reboot bottle
 */
void BottleManager::reboot()
{
  if (is_bottle_not_null())
  {
    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    std::thread t(
        [wine64 = active_bottle_->use_wine64(), wine_bin_path, wine_prefix, debug_log_level, logging_stderr = std::move(is_logging_stderr_),
         debug_logging = std::move(is_debug_logging), output_logging_mutex = std::ref(output_loging_mutex_),
         logging_bottle_prefix = std::ref(logging_bottle_prefix_), output_logging = std::ref(output_logging_),
         write_log_dispatcher = &write_log_dispatcher_, error_message_mutex = std::ref(error_message_thread_mutex_),
         error_message = std::ref(error_message_thread_), error_dispatcher = &error_message_thread_dispatcher_]
        {
          // An exception escaping a detached thread function terminates WineGUI, so report it instead
          try
          {
            prepare_geproton_support(wine_bin_path);
            string output =
                Helper::run_program_under_wine(wine64, wine_prefix, debug_log_level, "wineboot -r", "", {}, true, logging_stderr, wine_bin_path);
            if (debug_logging && !output.empty())
            {
              {
                std::lock_guard<std::mutex> lock(output_logging_mutex);
                logging_bottle_prefix.get() = wine_prefix;
                output_logging.get() = output;
              }
              write_log_dispatcher->emit();
            }
          }
          catch (const std::exception& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex.get());
              error_message.get() = error.what();
            }
            error_dispatcher->emit();
          }
        });
    t.detach();
    main_window_.show_info_message("Machine emulate reboot requested.");
  }
}

/**
 * \brief Update bottle
 */
void BottleManager::update()
{
  if (is_bottle_not_null())
  {
    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    std::thread t(
        [wine64 = active_bottle_->use_wine64(), wine_bin_path, wine_prefix, debug_log_level, update_bottles_dispatcher = &update_bottles_dispatcher_,
         logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
         output_logging_mutex = std::ref(output_loging_mutex_), logging_bottle_prefix = std::ref(logging_bottle_prefix_),
         output_logging = std::ref(output_logging_), write_log_dispatcher = &write_log_dispatcher_,
         error_message_mutex = std::ref(error_message_thread_mutex_), error_message = std::ref(error_message_thread_),
         error_dispatcher = &error_message_thread_dispatcher_]
        {
          // An exception escaping a detached thread function terminates WineGUI, so report it instead.
          // The bottles are refreshed in every case, also on failure, so the list never shows stale state.
          try
          {
            prepare_geproton_support(wine_bin_path);
            string output =
                Helper::run_program_under_wine(wine64, wine_prefix, debug_log_level, "wineboot -u", "", {}, true, logging_stderr, wine_bin_path);
            if (debug_logging && !output.empty())
            {
              {
                std::lock_guard<std::mutex> lock(output_logging_mutex);
                logging_bottle_prefix.get() = wine_prefix;
                output_logging.get() = output;
              }
              write_log_dispatcher->emit();
            }
            Helper::wait_until_wineserver_is_terminated(wine_prefix, wine_bin_path);
          }
          catch (const std::exception& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex.get());
              error_message.get() = error.what();
            }
            error_dispatcher->emit();
          }
          // Emit update bottles (via dispatcher, so the GUI update can take place in the GUI thread)
          update_bottles_dispatcher->emit();
        });
    t.detach();
  }
}

/**
 * \brief Open debug log of current bottle
 */
void BottleManager::open_log_file()
{
  if (is_bottle_not_null())
  {
    string log_file_path = Helper::get_log_file_path(active_bottle_->wine_location());
    if (Helper::file_exists(log_file_path))
    {
      if (!Gio::AppInfo::launch_default_for_uri(Glib::filename_to_uri(log_file_path)))
      {
        main_window_.show_error_message("Could not open log file.");
      }
    }
    else
    {
      main_window_.show_warning_message("There is no log file present (yet).\n\nPlease, be sure you <b>enabled</b> debug logging in the Edit "
                                        "window.\n\n Also did you ran something already?",
                                        true);
    }
  }
}

/**
 * \brief Kill running processes in bottle
 */
void BottleManager::kill_processes()
{
  if (is_bottle_not_null())
  {
    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    std::thread t(
        [wine64 = active_bottle_->use_wine64(), wine_bin_path, wine_prefix, debug_log_level, logging_stderr = std::move(is_logging_stderr_),
         debug_logging = std::move(is_debug_logging), output_logging_mutex = std::ref(output_loging_mutex_),
         logging_bottle_prefix = std::ref(logging_bottle_prefix_), output_logging = std::ref(output_logging_),
         write_log_dispatcher = &write_log_dispatcher_, error_message_mutex = std::ref(error_message_thread_mutex_),
         error_message = std::ref(error_message_thread_), error_dispatcher = &error_message_thread_dispatcher_]
        {
          // An exception escaping a detached thread function terminates WineGUI, so report it instead
          try
          {
            prepare_geproton_support(wine_bin_path);
            string output =
                Helper::run_program_under_wine(wine64, wine_prefix, debug_log_level, "wineboot -k", "", {}, true, logging_stderr, wine_bin_path);
            if (debug_logging && !output.empty())
            {
              {
                std::lock_guard<std::mutex> lock(output_logging_mutex);
                logging_bottle_prefix.get() = wine_prefix;
                output_logging.get() = output;
              }
              write_log_dispatcher->emit();
            }
          }
          catch (const std::exception& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex.get());
              error_message.get() = error.what();
            }
            error_dispatcher->emit();
          }
        });
    t.detach();
    main_window_.show_info_message("Kill processes requested.");
  }
}

/**
 * \brief Install D3DX9 (DirectX 9 OpenGL)
 * \param[in] parent Parent GTK window were the request is coming from
 * \param[in] version Version of additional DirectX 9 DLLs, eg. 26 (for default use: "")
 */
void BottleManager::install_d3dx9(Gtk::Window* parent, const string& version)
{
  if (is_bottle_not_null())
  {
    // Before we execute the install, show busy dialog
    main_window_.show_busy_install_dialog(*parent, "Installing D3DX9 (OpenGL implementation of DirectX 9).");

    string package = "d3dx9";
    if (version != "")
    {
      package += "_" + version;
    }
    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    auto winetricks_env_vars = active_bottle_->env_vars();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    string program = "winetricks -q " + package;
    // finished_package_install_dispatcher signal is needed in order to close the busy dialog again
    std::thread t(
        [wine64 = active_bottle_->use_wine64(), wine_prefix, wine_bin_path, winetricks_env_vars, debug_log_level, program,
         logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
         output_logging_mutex = std::ref(output_loging_mutex_), logging_bottle_prefix = std::ref(logging_bottle_prefix_),
         output_logging = std::ref(output_logging_), write_log_dispatcher = &write_log_dispatcher_,
         finish_dispatcher = &finished_package_install_dispatcher, error_message_mutex = std::ref(error_message_thread_mutex_),
         error_message = std::ref(error_message_thread_), error_dispatcher = &error_message_thread_dispatcher_]
        {
          // An exception escaping a detached thread function terminates WineGUI, so report it instead.
          // The finish dispatcher is emitted in every case, also on failure, otherwise the busy dialog
          // would stay open forever. Note that a non-zero exit code does not throw (see
          // Helper::close_exec_stream), so a failing winetricks verb still follows its usual path.
          try
          {
            prepare_geproton_support(wine_bin_path);
            string output = Helper::run_program_under_wine(wine64, wine_prefix, debug_log_level, program, "", winetricks_env_vars, true,
                                                           logging_stderr, wine_bin_path);
            if (debug_logging && !output.empty())
            {
              {
                std::lock_guard<std::mutex> lock(output_logging_mutex);
                logging_bottle_prefix.get() = wine_prefix;
                output_logging.get() = output;
              }
              write_log_dispatcher->emit();
            }
            Helper::wait_until_wineserver_is_terminated(wine_prefix, wine_bin_path);
          }
          catch (const std::exception& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex.get());
              error_message.get() = error.what();
            }
            error_dispatcher->emit();
          }
          finish_dispatcher->emit();
        });
    t.detach();
  }
}

/**
 * \brief Install Gallium Nine Standalone (Direct3D 9 via the Mesa Gallium driver)
 * Renders Direct3D 9 directly through the Mesa Gallium driver instead of translating
 * to OpenGL/Vulkan, giving a smoother gaming experience and increased FPS.
 * Requires a Mesa Gallium driver (eg. AMD or Intel GPUs).
 * \param[in] parent Parent GTK window were the request is coming from
 */
void BottleManager::install_gallium_nine(Gtk::Window* parent)
{
  if (is_bottle_not_null())
  {
    // Before we execute the install, show busy dialog
    main_window_.show_busy_install_dialog(*parent, "Installing Gallium Nine (DirectX 9 directly via the Mesa graphics driver).\n");

    string package = "galliumnine";
    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    auto winetricks_env_vars = active_bottle_->env_vars();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    string program = "winetricks -q " + package;
    // finished_package_install_dispatcher signal is needed in order to close the busy dialog again
    std::thread t(
        [wine64 = active_bottle_->use_wine64(), wine_prefix, wine_bin_path, winetricks_env_vars, debug_log_level, program,
         logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
         output_logging_mutex = std::ref(output_loging_mutex_), logging_bottle_prefix = std::ref(logging_bottle_prefix_),
         output_logging = std::ref(output_logging_), write_log_dispatcher = &write_log_dispatcher_,
         update_bottles_dispatcher = &update_bottles_dispatcher_, finish_dispatcher = &finished_package_install_dispatcher,
         error_message_mutex = std::ref(error_message_thread_mutex_), error_message = std::ref(error_message_thread_),
         error_dispatcher = &error_message_thread_dispatcher_]
        {
          // An exception escaping a detached thread function terminates WineGUI, so report it instead.
          // The finish dispatcher is emitted in every case, also on failure, otherwise the busy dialog
          // would stay open forever.
          try
          {
            prepare_geproton_support(wine_bin_path);
            string output = Helper::run_program_under_wine(wine64, wine_prefix, debug_log_level, program, "", winetricks_env_vars, true,
                                                           logging_stderr, wine_bin_path);
            if (debug_logging && !output.empty())
            {
              {
                std::lock_guard<std::mutex> lock(output_logging_mutex);
                logging_bottle_prefix.get() = wine_prefix;
                output_logging.get() = output;
              }
              write_log_dispatcher->emit();
            }
            Helper::wait_until_wineserver_is_terminated(wine_prefix, wine_bin_path);
            // When the install actually succeeded (winetricks ran ninewinecfg -e, which sets the 'd3d9'
            // DLL override), add a custom app shortcut for the Gallium Nine settings GUI (ninewinecfg.exe),
            // so the user can enable/disable Gallium Nine afterwards (and remove the shortcut again if desired)
            bool added_shortcut = false;
            try
            {
              if (Helper::get_dll_override(wine_prefix, "d3d9"))
              {
                added_shortcut = BottleManager::add_gallium_nine_shortcut(wine_prefix);
              }
            }
            catch (const std::runtime_error& error)
            {
              std::cout << "Error: " << error.what() << std::endl;
            }
            if (added_shortcut)
            {
              // Refresh the bottles so the new app shortcut shows up in the application list
              update_bottles_dispatcher->emit();
            }
          }
          catch (const std::exception& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex.get());
              error_message.get() = error.what();
            }
            error_dispatcher->emit();
          }
          finish_dispatcher->emit();
        });
    t.detach();
  }
}

/**
 * \brief Add a custom app shortcut for the Gallium Nine settings GUI (ninewinecfg.exe) to the bottle config,
 * unless an app with the same command is already present in the app list (eg. added by a previous install)
 * \param[in] wine_prefix Bottle prefix
 * \return True when the shortcut is added, false when it was already present (or could not be saved)
 */
bool BottleManager::add_gallium_nine_shortcut(const string& wine_prefix)
{
  static const string gallium_nine_command = "ninewinecfg.exe";

  // Read existing config data
  BottleConfigData bottle_config;
  std::map<int, ApplicationData> app_list;
  std::tie(bottle_config, app_list) = BottleConfigFile::read_config_file(wine_prefix);

  // Do not add the app shortcut again, if it's already present
  for (const auto& [_, app_data] : app_list)
  {
    if (app_data.command == gallium_nine_command)
      return false;
  }

  int new_index = (!app_list.empty()) ? std::prev(app_list.end())->first + 1 : 0;
  ApplicationData new_app;
  new_app.name = "Gallium Nine Settings";
  new_app.description = "Gallium Nine settings panel (DirectX 9)";
  new_app.command = gallium_nine_command;
  app_list.insert(std::pair<int, ApplicationData>(new_index, new_app));

  if (!BottleConfigFile::write_config_file(wine_prefix, bottle_config, app_list))
  {
    std::cout << "Error: Could not write bottle config file (during adding the Gallium Nine app shortcut)." << std::endl;
    return false;
  }
  return true;
}

/**
 * \brief Install DXVK (Vulkan based DirectX 9/10/11)
 * Note: initially only Direct3D 10 & 11 was supported by DXVK. But now also Direct3D 9.
 * \param[in] parent Parent GTK window were the request is coming from
 * \param[in] version Version of DXVK, eg. 151 (for default use: "latest")
 */
void BottleManager::install_dxvk(Gtk::Window* parent, const string& version)
{
  if (is_bottle_not_null())
  {
    if (Helper::is_geproton_runner(active_bottle_->wine_bin_path()))
    {
      if (active_bottle_->bit() == BottleTypes::Bit::win32)
      {
        main_window_.show_error_message(
            "GE-Proton supports only 64-bit WineGUI bottles. Select a regular Wine runner before installing DXVK in this 32-bit bottle.");
        return;
      }
      main_window_.show_info_message("GE-Proton already manages its bundled DXVK. WineGUI will not overwrite that installation.");
      return;
    }
    // Before we execute the install, show busy dialog
    main_window_.show_busy_install_dialog(*parent, "Installing DXVK (Vulkan-based implementation of DirectX 9, 10 and 11).\n");

    string package = "dxvk";
    if (version != "latest")
    {
      package += version;
    }
    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    auto winetricks_env_vars = active_bottle_->env_vars();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    string program = "winetricks -q " + package;
    // finished_package_install_dispatcher signal is needed in order to close the busy dialog again
    std::thread t(
        [wine64 = active_bottle_->use_wine64(), wine_prefix, wine_bin_path, winetricks_env_vars, debug_log_level, program,
         logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
         output_logging_mutex = std::ref(output_loging_mutex_), logging_bottle_prefix = std::ref(logging_bottle_prefix_),
         output_logging = std::ref(output_logging_), write_log_dispatcher = &write_log_dispatcher_,
         finish_dispatcher = &finished_package_install_dispatcher, error_message_mutex = std::ref(error_message_thread_mutex_),
         error_message = std::ref(error_message_thread_), error_dispatcher = &error_message_thread_dispatcher_]
        {
          // An exception escaping a detached thread function terminates WineGUI, so report it instead.
          // The finish dispatcher is emitted in every case, also on failure, otherwise the busy dialog
          // would stay open forever. Note that a non-zero exit code does not throw (see
          // Helper::close_exec_stream), so a failing winetricks verb still follows its usual path.
          try
          {
            prepare_geproton_support(wine_bin_path);
            string output = Helper::run_program_under_wine(wine64, wine_prefix, debug_log_level, program, "", winetricks_env_vars, true,
                                                           logging_stderr, wine_bin_path);
            if (debug_logging && !output.empty())
            {
              {
                std::lock_guard<std::mutex> lock(output_logging_mutex);
                logging_bottle_prefix.get() = wine_prefix;
                output_logging.get() = output;
              }
              write_log_dispatcher->emit();
            }
            Helper::wait_until_wineserver_is_terminated(wine_prefix, wine_bin_path);
          }
          catch (const std::exception& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex.get());
              error_message.get() = error.what();
            }
            error_dispatcher->emit();
          }
          finish_dispatcher->emit();
        });
    t.detach();
  }
}

/**
 * \brief Install vkd3d-proton (Vulkan based DirectX 12)
 * \param[in] parent Parent GTK window were the request is coming from
 */
void BottleManager::install_vkd3d(Gtk::Window* parent)
{
  if (is_bottle_not_null())
  {
    if (Helper::is_geproton_runner(active_bottle_->wine_bin_path()))
    {
      if (active_bottle_->bit() == BottleTypes::Bit::win32)
      {
        main_window_.show_error_message(
            "GE-Proton supports only 64-bit WineGUI bottles. Select a regular Wine runner before installing VKD3D-Proton in this 32-bit bottle.");
        return;
      }
      main_window_.show_info_message("GE-Proton already manages its bundled VKD3D-Proton. WineGUI will not overwrite that installation.");
      return;
    }
    // Before we execute the install, show busy dialog
    main_window_.show_busy_install_dialog(*parent, "Installing VKD3D (Vulkan-based implementation of DirectX 12).\n");

    string package = "vkd3d";
    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    auto winetricks_env_vars = active_bottle_->env_vars();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    string program = "winetricks -q " + package;
    // finished_package_install_dispatcher signal is needed in order to close the busy dialog again
    std::thread t(
        [wine64 = active_bottle_->use_wine64(), wine_prefix, wine_bin_path, winetricks_env_vars, debug_log_level, program,
         logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
         output_logging_mutex = std::ref(output_loging_mutex_), logging_bottle_prefix = std::ref(logging_bottle_prefix_),
         output_logging = std::ref(output_logging_), write_log_dispatcher = &write_log_dispatcher_,
         finish_dispatcher = &finished_package_install_dispatcher, error_message_mutex = std::ref(error_message_thread_mutex_),
         error_message = std::ref(error_message_thread_), error_dispatcher = &error_message_thread_dispatcher_]
        {
          // An exception escaping a detached thread function terminates WineGUI, so report it instead.
          // The finish dispatcher is emitted in every case, also on failure, otherwise the busy dialog
          // would stay open forever. Note that a non-zero exit code does not throw (see
          // Helper::close_exec_stream), so a failing winetricks verb still follows its usual path.
          try
          {
            prepare_geproton_support(wine_bin_path);
            string output = Helper::run_program_under_wine(wine64, wine_prefix, debug_log_level, program, "", winetricks_env_vars, true,
                                                           logging_stderr, wine_bin_path);
            if (debug_logging && !output.empty())
            {
              {
                std::lock_guard<std::mutex> lock(output_logging_mutex);
                logging_bottle_prefix.get() = wine_prefix;
                output_logging.get() = output;
              }
              write_log_dispatcher->emit();
            }
            Helper::wait_until_wineserver_is_terminated(wine_prefix, wine_bin_path);
          }
          catch (const std::exception& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex.get());
              error_message.get() = error.what();
            }
            error_dispatcher->emit();
          }
          finish_dispatcher->emit();
        });
    t.detach();
  }
}

/**
 * \brief Install MS Visual C++ Redistributable Package
 * \param[in] parent Parent GTK window were the request is coming from
 * \param[in] version Version of Visual C++, eg. 6, 2010, 2013, 2015, 2019 (no default)
 */
void BottleManager::install_visual_cpp_package(Gtk::Window* parent, const string& version)
{
  if (is_bottle_not_null())
  {
    // Before we execute the install, show busy dialog
    main_window_.show_busy_install_dialog(*parent, "Installing Visual C++ package (" + version + ").");

    string package = "vcrun" + version;
    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    auto winetricks_env_vars = active_bottle_->env_vars();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    string program = "winetricks -q " + package;
    // finished_package_install_dispatcher signal is needed in order to close the busy dialog again
    std::thread t(
        [wine64 = active_bottle_->use_wine64(), wine_prefix, wine_bin_path, winetricks_env_vars, debug_log_level, program,
         logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
         output_logging_mutex = std::ref(output_loging_mutex_), logging_bottle_prefix = std::ref(logging_bottle_prefix_),
         output_logging = std::ref(output_logging_), write_log_dispatcher = &write_log_dispatcher_,
         finish_dispatcher = &finished_package_install_dispatcher, error_message_mutex = std::ref(error_message_thread_mutex_),
         error_message = std::ref(error_message_thread_), error_dispatcher = &error_message_thread_dispatcher_]
        {
          // An exception escaping a detached thread function terminates WineGUI, so report it instead.
          // The finish dispatcher is emitted in every case, also on failure, otherwise the busy dialog
          // would stay open forever. Note that a non-zero exit code does not throw (see
          // Helper::close_exec_stream), so a failing winetricks verb still follows its usual path.
          try
          {
            prepare_geproton_support(wine_bin_path);
            string output = Helper::run_program_under_wine(wine64, wine_prefix, debug_log_level, program, "", winetricks_env_vars, true,
                                                           logging_stderr, wine_bin_path);
            if (debug_logging && !output.empty())
            {
              {
                std::lock_guard<std::mutex> lock(output_logging_mutex);
                logging_bottle_prefix.get() = wine_prefix;
                output_logging.get() = output;
              }
              write_log_dispatcher->emit();
            }
            Helper::wait_until_wineserver_is_terminated(wine_prefix, wine_bin_path);
          }
          catch (const std::exception& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex.get());
              error_message.get() = error.what();
            }
            error_dispatcher->emit();
          }
          finish_dispatcher->emit();
        });
    t.detach();
  }
}

/**
 * \brief Install MS .NET (deinstall Mono first if needed)
 * Idea: Install dotnet_verifier by default with it?
 * \param[in] parent Parent GTK window were the request is coming from
 * \param[in] version Version of .NET, eg. '35' for 3.5, '471' for 4.7.1 or '35sp1' for 3.5 SP1 (no default)
 */
void BottleManager::install_dot_net(Gtk::Window* parent, const string& version)
{
  if (is_bottle_not_null())
  {
    auto dialog = main_window_.show_question_dialog(parent, "Install .NET in this machine?\n\nWineGUI will uninstall Wine Mono first. "
                                                            "Applications that depend on Mono may stop working.");
    dialog->set_destructive_action("Install .NET");
    dialog->signal_response.connect(
        [this, parent, version](DialogWindow::ResponseType result)
        {
          if (result == DialogWindow::ResponseType::YES)
          {
            // Before we execute the install, show busy dialog
            main_window_.show_busy_install_dialog(*parent, "Installing Native .NET package (v" + version + ").\nThis may take quite some time!\n");

            string deinstall_command = this->get_deinstall_mono_command();

            string package = "dotnet" + version;
            string wine_prefix = active_bottle_->wine_location();
            string wine_bin_path = active_bottle_->wine_bin_path();
            auto winetricks_env_vars = active_bottle_->env_vars();
            bool wine_64_bit = active_bottle_->use_wine64();
            bool is_debug_logging = active_bottle_->is_debug_logging();
            int debug_log_level = active_bottle_->debug_log_level();
            // I can't use -q with .NET installs
            string install_command = "winetricks " + package;
            // finished_package_install_dispatcher signal is needed in order to close the busy dialog again
            std::thread t(
                [wine64 = active_bottle_->use_wine64(), wine_prefix, wine_bin_path, winetricks_env_vars, wine_64_bit, debug_log_level,
                 deinstall_command, install_command, logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
                 output_logging_mutex = std::ref(output_loging_mutex_), logging_bottle_prefix = std::ref(logging_bottle_prefix_),
                 output_logging = std::ref(output_logging_), write_log_dispatcher = &write_log_dispatcher_,
                 finish_dispatcher = &finished_package_install_dispatcher, error_message_mutex = std::ref(error_message_thread_mutex_),
                 error_message = std::ref(error_message_thread_), error_dispatcher = &error_message_thread_dispatcher_]
                {
                  // An exception escaping a detached thread function terminates WineGUI, so report it instead.
                  // The finish dispatcher is emitted in every case, also on failure, otherwise the busy dialog
                  // would stay open forever.
                  try
                  {
                    prepare_geproton_support(wine_bin_path);
                    string output;
                    if (!deinstall_command.empty())
                      output += Helper::run_program_under_wine(wine_64_bit, wine_prefix, debug_log_level, deinstall_command, "", winetricks_env_vars,
                                                               true, logging_stderr, wine_bin_path);
                    output += Helper::run_program_under_wine(wine_64_bit, wine_prefix, debug_log_level, install_command, "", winetricks_env_vars,
                                                             true, logging_stderr, wine_bin_path);
                    if (debug_logging && !output.empty())
                    {
                      {
                        std::lock_guard<std::mutex> lock(output_logging_mutex);
                        logging_bottle_prefix.get() = wine_prefix;
                        output_logging.get() = output;
                      }
                      write_log_dispatcher->emit();
                    }
                    Helper::wait_until_wineserver_is_terminated(wine_prefix, wine_bin_path);
                  }
                  catch (const std::exception& error)
                  {
                    {
                      std::lock_guard<std::mutex> lock(error_message_mutex.get());
                      error_message.get() = error.what();
                    }
                    error_dispatcher->emit();
                  }
                  finish_dispatcher->emit();
                });
            t.detach();
          }
        });
  }
}

/**
 * \brief (Re)install Wine Mono. Useful to repair a broken Mono/.NET support,
 * eg. after native .NET was installed. Any existing Wine Mono is uninstalled first,
 * then a Wine boot update is triggered which makes Wine fetch and install the
 * matching Wine Mono MSI from https://dl.winehq.org/wine/wine-mono/ automatically.
 * \param[in] parent Parent GTK window were the request is coming from
 */
void BottleManager::install_mono(Gtk::Window* parent)
{
  if (is_bottle_not_null())
  {
    // Before we execute the install, show busy dialog
    main_window_.show_busy_install_dialog(*parent,
                                          "(Re)installing Wine Mono.\nWine will fetch the matching Wine Mono MSI, this may take some time!\n");

    // Uninstall any existing (possibly broken) Wine Mono first
    string deinstall_command = this->get_deinstall_mono_command();

    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    auto winetricks_env_vars = active_bottle_->env_vars();
    auto mono_install_env_vars = winetricks_env_vars;
    mono_install_env_vars.emplace_back("WINEDLLOVERRIDES", "mscoree=b");
    bool wine_64_bit = active_bottle_->use_wine64();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    // A Wine boot update makes Wine detect the missing Mono and (re)install the
    // correct Wine Mono MSI, matching the bottle's Wine version.
    // Force mscoree to 'builtin' so Wine's Mono auto-installer is triggered, even when a
    // previous native .NET install left mscoree overridden to 'native'.
    string install_command = "wineboot -u";
    // finished_package_install_dispatcher signal is needed in order to close the busy dialog again
    std::thread t(
        [wine64 = active_bottle_->use_wine64(), wine_prefix, wine_bin_path, winetricks_env_vars, mono_install_env_vars, wine_64_bit, debug_log_level,
         deinstall_command, install_command, logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
         output_logging_mutex = std::ref(output_loging_mutex_), logging_bottle_prefix = std::ref(logging_bottle_prefix_),
         output_logging = std::ref(output_logging_), write_log_dispatcher = &write_log_dispatcher_,
         finish_dispatcher = &finished_package_install_dispatcher, error_message_mutex = std::ref(error_message_thread_mutex_),
         error_message = std::ref(error_message_thread_), error_dispatcher = &error_message_thread_dispatcher_]
        {
          // An exception escaping a detached thread function terminates WineGUI, so report it instead.
          // The finish dispatcher is emitted in every case, also on failure, otherwise the busy dialog
          // would stay open forever. Note that a non-zero exit code does not throw (see
          // Helper::close_exec_stream), so a failing winetricks verb still follows its usual path.
          try
          {
            prepare_geproton_support(wine_bin_path);
            string output;
            if (!deinstall_command.empty())
              output += Helper::run_program_under_wine(wine_64_bit, wine_prefix, debug_log_level, deinstall_command, "", winetricks_env_vars, true,
                                                       logging_stderr, wine_bin_path);
            output += Helper::run_program_under_wine(wine_64_bit, wine_prefix, debug_log_level, install_command, "", mono_install_env_vars, true,
                                                     logging_stderr, wine_bin_path);
            if (debug_logging && !output.empty())
            {
              {
                std::lock_guard<std::mutex> lock(output_logging_mutex);
                logging_bottle_prefix.get() = wine_prefix;
                output_logging.get() = output;
              }
              write_log_dispatcher->emit();
            }
            Helper::wait_until_wineserver_is_terminated(wine_prefix, wine_bin_path);
          }
          catch (const std::exception& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex.get());
              error_message.get() = error.what();
            }
            error_dispatcher->emit();
          }
          finish_dispatcher->emit();
        });
    t.detach();
  }
}

/**
 * \brief Install core fonts (which is often enough)
 * \param[in] parent Parent GTK window were the request is coming from
 */
void BottleManager::install_core_fonts(Gtk::Window* parent)
{
  if (is_bottle_not_null())
  {
    // Before we execute the install, show busy dialog
    main_window_.show_busy_install_dialog(*parent, "Installing MS Core fonts.");

    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    auto winetricks_env_vars = active_bottle_->env_vars();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    string program = "winetricks -q corefonts";
    // finished_package_install_dispatcher signal is needed in order to close the busy dialog again
    std::thread t(
        [wine64 = active_bottle_->use_wine64(), wine_prefix, wine_bin_path, winetricks_env_vars, debug_log_level, program,
         logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
         output_logging_mutex = std::ref(output_loging_mutex_), logging_bottle_prefix = std::ref(logging_bottle_prefix_),
         output_logging = std::ref(output_logging_), write_log_dispatcher = &write_log_dispatcher_,
         finish_dispatcher = &finished_package_install_dispatcher, error_message_mutex = std::ref(error_message_thread_mutex_),
         error_message = std::ref(error_message_thread_), error_dispatcher = &error_message_thread_dispatcher_]
        {
          // An exception escaping a detached thread function terminates WineGUI, so report it instead.
          // The finish dispatcher is emitted in every case, also on failure, otherwise the busy dialog
          // would stay open forever. Note that a non-zero exit code does not throw (see
          // Helper::close_exec_stream), so a failing winetricks verb still follows its usual path.
          try
          {
            prepare_geproton_support(wine_bin_path);
            string output = Helper::run_program_under_wine(wine64, wine_prefix, debug_log_level, program, "", winetricks_env_vars, true,
                                                           logging_stderr, wine_bin_path);
            if (debug_logging && !output.empty())
            {
              {
                std::lock_guard<std::mutex> lock(output_logging_mutex);
                logging_bottle_prefix.get() = wine_prefix;
                output_logging.get() = output;
              }
              write_log_dispatcher->emit();
            }
            Helper::wait_until_wineserver_is_terminated(wine_prefix, wine_bin_path);
          }
          catch (const std::exception& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex.get());
              error_message.get() = error.what();
            }
            error_dispatcher->emit();
          }
          finish_dispatcher->emit();
        });
    t.detach();
  }
}

/**
 * \brief Install liberation fonts, open-source (which is often enough)
 * \param[in] parent Parent GTK window were the request is coming from
 */
void BottleManager::install_liberation(Gtk::Window* parent)
{
  if (is_bottle_not_null())
  {
    // Before we execute the install, show busy dialog
    main_window_.show_busy_install_dialog(*parent, "Installing Liberation open-source fonts.");

    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    auto winetricks_env_vars = active_bottle_->env_vars();
    bool is_debug_logging = active_bottle_->is_debug_logging();
    int debug_log_level = active_bottle_->debug_log_level();
    string program = "winetricks -q liberation";
    // finished_package_install_dispatcher signal is needed in order to close the busy dialog again
    std::thread t(
        [wine64 = active_bottle_->use_wine64(), wine_prefix, wine_bin_path, winetricks_env_vars, debug_log_level, program,
         logging_stderr = std::move(is_logging_stderr_), debug_logging = std::move(is_debug_logging),
         output_logging_mutex = std::ref(output_loging_mutex_), logging_bottle_prefix = std::ref(logging_bottle_prefix_),
         output_logging = std::ref(output_logging_), write_log_dispatcher = &write_log_dispatcher_,
         finish_dispatcher = &finished_package_install_dispatcher, error_message_mutex = std::ref(error_message_thread_mutex_),
         error_message = std::ref(error_message_thread_), error_dispatcher = &error_message_thread_dispatcher_]
        {
          // An exception escaping a detached thread function terminates WineGUI, so report it instead.
          // The finish dispatcher is emitted in every case, also on failure, otherwise the busy dialog
          // would stay open forever. Note that a non-zero exit code does not throw (see
          // Helper::close_exec_stream), so a failing winetricks verb still follows its usual path.
          try
          {
            prepare_geproton_support(wine_bin_path);
            string output = Helper::run_program_under_wine(wine64, wine_prefix, debug_log_level, program, "", winetricks_env_vars, true,
                                                           logging_stderr, wine_bin_path);
            if (debug_logging && !output.empty())
            {
              {
                std::lock_guard<std::mutex> lock(output_logging_mutex);
                logging_bottle_prefix.get() = wine_prefix;
                output_logging.get() = output;
              }
              write_log_dispatcher->emit();
            }
            Helper::wait_until_wineserver_is_terminated(wine_prefix, wine_bin_path);
          }
          catch (const std::exception& error)
          {
            {
              std::lock_guard<std::mutex> lock(error_message_mutex.get());
              error_message.get() = error.what();
            }
            error_dispatcher->emit();
          }
          finish_dispatcher->emit();
        });
    t.detach();
  }
}

/*************************************************************
 * Private member functions                                  *
 *************************************************************/

/**
 * \brief Load general configuration values from file and save them
 * \return GeneralConfigData
 */
GeneralConfigData BottleManager::load_and_save_general_config()
{
  GeneralConfigData general_config = GeneralConfigFile::read_config_file();
  bottle_location_ = general_config.default_folder;
  is_display_default_wine_machine_ = general_config.display_default_wine_machine;
  is_wine64_bit_ = Helper::determine_wine_executable() == 1;
  is_logging_stderr_ = general_config.enable_logging_stderr;
  return general_config;
}

bool BottleManager::is_bottle_not_null()
{
  bool is_null = (active_bottle_ == nullptr);
  if (is_null)
  {
    main_window_.show_error_message("No Windows Machine selected/empty. First create a new machine!\n\nAborted.");
  }
  return !is_null;
}

/**
 * \brief Wine Mono deinstall command, run before installing native .NET
 * \return uninstall Mono command
 * Note: When nothing todo, the command will be an empty string.
 */
string BottleManager::get_deinstall_mono_command()
{
  string command = "";
  if (active_bottle_ != nullptr)
  {
    string wine_prefix = active_bottle_->wine_location();
    string wine_bin_path = active_bottle_->wine_bin_path();
    string guid = Helper::get_wine_guid(active_bottle_->use_wine64(), wine_prefix, "Wine Mono Runtime", wine_bin_path);

    if (!guid.empty())
    {
      command = "uninstaller --remove '{" + guid + "}'";
    }
  }
  return command;
}

/**
 * \brief Create wine BottleItem objects and add them to a list.
 * \param[in] bottle_dirs  The list of bottle directories
 * \returns Array of Bottle Items
 */
std::list<BottleItem> BottleManager::create_wine_bottles(const std::vector<string>& bottle_dirs)
{
  std::list<BottleItem> bottles;
  // Re-probe on each refresh so upgrades and replacements are picked up.
  Helper::WineVersionCache versions;
  BottleConfigFile::MachineOwners owners;

  // Retrieve detailed info for each wine bottle prefix
  for (const string& prefix : bottle_dirs)
  {
    // Reset variables
    Glib::ustring folder_name = "";
    Glib::ustring virtual_desktop = "";
    BottleTypes::Bit bit = BottleTypes::Bit::win32;
    Glib::ustring c_drive_location = "- Unknown -";
    Glib::ustring last_time_wine_updated = "- Unknown -";
    BottleTypes::AudioDriver audio_driver = BottleTypes::AudioDriver::pulseaudio;
    BottleTypes::Windows windows = WineDefaults::WindowsOs;
    bool status = false;

    // Retrieve bottle config data & custom app list
    BottleConfigData bottle_config;
    std::map<int, ApplicationData> bottle_app_list;
    std::tie(bottle_config, bottle_app_list) = BottleConfigFile::read_config_file(prefix, &owners);
    const auto shortcut_failures = Helper::refresh_managed_shortcuts(bottle_config.name, prefix, bottle_config, bottle_app_list, prefix,
                                                                     thread_install_update_winetricks_ ? &deferred_winetricks_shortcuts_ : nullptr);
    if (!shortcut_failures.empty())
    {
      string message = "WineGUI could not repair these managed shortcuts. Repair the selected runner or recreate the shortcuts:";
      for (const auto& shortcut : shortcut_failures)
        message += "\n" + shortcut;
      main_window_.show_error_message(message);
    }

    try
    {
      folder_name = Helper::get_folder_name(prefix);
    }
    catch (const std::runtime_error& error)
    {
      main_window_.show_error_message(error.what());
    }

    try
    {
      bit = Helper::get_windows_bitness(prefix);
    }
    catch (const std::runtime_error& error)
    {
      main_window_.show_error_message(error.what());
    }
    try
    {
      c_drive_location = Helper::get_c_letter_drive(prefix);
    }
    catch (const std::runtime_error& error)
    {
      main_window_.show_error_message(error.what());
    }
    try
    {
      last_time_wine_updated = Helper::get_last_wine_updated(prefix);
    }
    catch (const std::runtime_error& error)
    {
      main_window_.show_error_message(error.what());
    }
    try
    {
      audio_driver = Helper::get_audio_driver(prefix);
    }
    catch (const std::runtime_error& error)
    {
      main_window_.show_error_message(error.what());
    }
    {
      std::tuple<bool, BottleTypes::Windows, std::string> result = Helper::get_bottle_status_and_windows_version(prefix);
      status = std::get<0>(result);
      windows = std::get<1>(result);
      if (!status)
      {
        main_window_.show_error_message(std::get<2>(result));
      }
    }
    try
    {
      virtual_desktop = Helper::get_virtual_desktop(prefix);
    }
    catch (const std::runtime_error& error)
    {
      main_window_.show_error_message(error.what());
    }

    // Convert to Glib ustrings
    Glib::ustring name(bottle_config.name);
    Glib::ustring wine_bin_path_u(bottle_config.wine_bin_path);
    Glib::ustring description(bottle_config.description);
    Glib::ustring prefix_path(prefix);
    Glib::ustring wine_version = "?";
    if (bottle_config.load_error.empty())
    {
      try
      {
        wine_version = Helper::get_wine_version(bottle_config.use_wine64, prefix, bottle_config.wine_bin_path, &versions);
      }
      catch (const std::runtime_error& error)
      {
        std::cerr << error.what() << std::endl;
      }
    }
    // Informational only: whether the system Wine provides a separate wine64 binary. The actual binary
    // selection is driven by the per-bottle use_wine64 opt-in (default: the unified wine binary).
    bool is_bottle_wine64_bit = bottle_config.wine_bin_path.empty() ? is_wine64_bit_ : true;
    BottleItem bottle(name, folder_name, wine_bin_path_u, description, status, windows, bit, wine_version, is_bottle_wine64_bit, prefix_path,
                      c_drive_location, last_time_wine_updated, audio_driver, virtual_desktop, bottle_config.logging_enabled,
                      bottle_config.debug_log_level, bottle_config.use_wine64, bottle_config.cpu_core_limit, bottle_config.env_vars, bottle_app_list);
    bottle.library = std::move(bottle_config.library);
    bottle.config_error = bottle_config.load_error;
    bottles.emplace_back(bottle);
  }
  return bottles;
}
