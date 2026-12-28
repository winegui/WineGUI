#include "custom_machines.h"
#include "helper.h"
#include "machine_icon.h"
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <gio/gdesktopappinfo.h>
#include <giomm/init.h>
#include <glibmm/fileutils.h>
#include <glibmm/miscutils.h>
#include <glibmm/shell.h>
#include <gtest/gtest.h>
#include <signal.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;

class ScopedPath
{
public:
  explicit ScopedPath(const std::string& value)
  {
    const char* current = std::getenv("PATH");
    had_original_ = current != nullptr;
    if (had_original_)
      original_ = current;
    if (setenv("PATH", value.c_str(), 1) != 0)
      throw std::runtime_error("Could not set PATH for test");
  }

  ~ScopedPath()
  {
    if (had_original_)
      setenv("PATH", original_.c_str(), 1);
    else
      unsetenv("PATH");
  }

private:
  bool had_original_ = false;
  std::string original_;
};

class HelperTest : public ::testing::Test
{
protected:
  std::string test_dir;
  std::unique_ptr<ScopedPath> test_path;

  static void write_executable(const std::string& path, const std::string& script = "#!/bin/sh\nexit 0\n")
  {
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream(path) << script;
    fs::permissions(path, fs::perms::owner_all);
  }

  static void make_runner(const std::string& bin_dir)
  {
    write_executable(bin_dir + "/wine");
    write_executable(bin_dir + "/wineserver");
  }

  static std::vector<std::string> desktop_arguments(const std::string& line)
  {
    return Glib::shell_parse_argv(line);
  }

  static void SetUpTestSuite()
  {
    // Initialize Gio to prevent GLib warnings
    Gio::init();
  }

  void SetUp() override
  {
    test_dir = fs::temp_directory_path() / "winegui_helper_test";
    fs::create_directories(test_dir);
    make_runner(test_dir + "/system/bin");
    test_path = std::make_unique<ScopedPath>(test_dir + "/system/bin:" + (std::getenv("PATH") ? std::getenv("PATH") : ""));
    write_executable(Glib::build_filename(Glib::get_user_data_dir(), "winegui", "winetricks"));
    fs::remove_all(fs::path(Helper::get_umu_executable_location()).parent_path());
  }

  void TearDown() override
  {
    test_path.reset();
    if (fs::exists(test_dir))
    {
      fs::remove_all(test_dir);
    }
    fs::remove_all(fs::path(Helper::get_umu_executable_location()).parent_path());
  }
};

// Test dir_exists function
TEST_F(HelperTest, DirExistsTrue)
{
  EXPECT_TRUE(Helper::dir_exists(test_dir));
}

TEST_F(HelperTest, DirExistsFalse)
{
  std::string non_existent = test_dir + "/non_existent_dir";
  EXPECT_FALSE(Helper::dir_exists(non_existent));
}

TEST_F(HelperTest, DirExistsFileNotDirectory)
{
  std::string file_path = test_dir + "/test_file.txt";
  std::ofstream file(file_path);
  file << "test";
  file.close();

  EXPECT_FALSE(Helper::dir_exists(file_path));
}

// Test file_exists function
TEST_F(HelperTest, FileExistsTrue)
{
  std::string file_path = test_dir + "/test_file.txt";
  std::ofstream file(file_path);
  file << "test content";
  file.close();

  EXPECT_TRUE(Helper::file_exists(file_path));
}

TEST_F(HelperTest, FileExistsFalse)
{
  std::string non_existent = test_dir + "/non_existent_file.txt";
  EXPECT_FALSE(Helper::file_exists(non_existent));
}

TEST_F(HelperTest, FileExistsDirectoryNotFile)
{
  EXPECT_FALSE(Helper::file_exists(test_dir));
}

// Test create_dir function
TEST_F(HelperTest, CreateDirSuccess)
{
  std::string new_dir = test_dir + "/new_directory";
  EXPECT_FALSE(Helper::dir_exists(new_dir));

  bool result = Helper::create_dir(new_dir);
  EXPECT_TRUE(result);
  EXPECT_TRUE(Helper::dir_exists(new_dir));
}

TEST_F(HelperTest, CreateDirAlreadyExists)
{
  // create_dir throws exception when directory already exists
  EXPECT_THROW(Helper::create_dir(test_dir), Glib::Error);
  EXPECT_TRUE(Helper::dir_exists(test_dir));
}

TEST_F(HelperTest, CreateDirNestedPath)
{
  std::string nested_dir = test_dir + "/level1/level2/level3";
  bool result = Helper::create_dir(nested_dir);
  EXPECT_TRUE(result);
  EXPECT_TRUE(Helper::dir_exists(nested_dir));
}

TEST_F(HelperTest, MachineStorageCreatesMissingFoldersAndPreservesExistingMachines)
{
  const auto storage = test_dir + "/Wine machines/prefixes";
  Helper::prepare_machine_storage(storage);
  ASSERT_TRUE(fs::is_directory(storage));
  fs::create_directory(storage + "/Preview");
  std::ofstream(storage + "/Preview/winegui.ini") << "keep me";
  Helper::prepare_machine_storage(storage);
  EXPECT_EQ(Glib::file_get_contents(storage + "/Preview/winegui.ini"), "keep me");
}

TEST_F(HelperTest, MachineStorageRejectsInvalidLocationsWithoutReplacingFiles)
{
  const auto file = test_dir + "/regular-file";
  std::ofstream(file) << "keep me";
  EXPECT_THROW(Helper::prepare_machine_storage(""), std::runtime_error);
  EXPECT_THROW(Helper::prepare_machine_storage("relative/path"), std::runtime_error);
  EXPECT_THROW(Helper::prepare_machine_storage(file), std::runtime_error);
  EXPECT_THROW(Helper::prepare_machine_storage(file + "/prefixes"), std::runtime_error);
  EXPECT_EQ(Glib::file_get_contents(file), "keep me");
}

// Test encode_text function
TEST_F(HelperTest, EncodeTextBasic)
{
  std::string input = "Hello World";
  std::string result = Helper::encode_text(input);
  EXPECT_EQ(result, "Hello World");
}

TEST_F(HelperTest, EncodeTextWithAmpersand)
{
  std::string input = "Tom & Jerry";
  std::string result = Helper::encode_text(input);
  EXPECT_EQ(result, "Tom &amp; Jerry");
}

TEST_F(HelperTest, EncodeTextWithLessThan)
{
  std::string input = "5 < 10";
  std::string result = Helper::encode_text(input);
  // encode_text only encodes ampersand
  EXPECT_EQ(result, "5 < 10");
}

TEST_F(HelperTest, EncodeTextWithGreaterThan)
{
  std::string input = "10 > 5";
  std::string result = Helper::encode_text(input);
  // encode_text only encodes ampersand
  EXPECT_EQ(result, "10 > 5");
}

TEST_F(HelperTest, EncodeTextWithQuotes)
{
  std::string input = "He said \"Hello\"";
  std::string result = Helper::encode_text(input);
  // encode_text only encodes ampersand
  EXPECT_EQ(result, "He said \"Hello\"");
}

TEST_F(HelperTest, EncodeTextWithApostrophe)
{
  std::string input = "It's working";
  std::string result = Helper::encode_text(input);
  // encode_text only encodes ampersand
  EXPECT_EQ(result, "It's working");
}

TEST_F(HelperTest, EncodeTextMultipleSpecialChars)
{
  std::string input = "<tag attr=\"value\"> & 'text'";
  std::string result = Helper::encode_text(input);
  // encode_text only encodes ampersand
  EXPECT_EQ(result, "<tag attr=\"value\"> &amp; 'text'");
}

TEST_F(HelperTest, EncodeTextEmptyString)
{
  std::string input = "";
  std::string result = Helper::encode_text(input);
  EXPECT_EQ(result, "");
}

// Test string_to_icon function
TEST_F(HelperTest, StringToIconExeFile)
{
  std::string result = Helper::string_to_icon("program.exe");
  EXPECT_EQ(result, "default_app_file");
}

TEST_F(HelperTest, StringToIconMsiFile)
{
  std::string result = Helper::string_to_icon("installer.msi");
  EXPECT_EQ(result, "installer_file");
}

TEST_F(HelperTest, StringToIconLnkFile)
{
  std::string result = Helper::string_to_icon("shortcut.lnk");
  EXPECT_EQ(result, "link_file");
}

TEST_F(HelperTest, StringToIconTxtFile)
{
  std::string result = Helper::string_to_icon("document.txt");
  EXPECT_EQ(result, "text_file");
}

TEST_F(HelperTest, StringToIconPdfFile)
{
  std::string result = Helper::string_to_icon("document.pdf");
  EXPECT_EQ(result, "pdf_file");
}

TEST_F(HelperTest, StringToIconDocFile)
{
  std::string result = Helper::string_to_icon("document.doc");
  EXPECT_EQ(result, "word_document");
}

TEST_F(HelperTest, StringToIconDocxFile)
{
  std::string result = Helper::string_to_icon("document.docx");
  EXPECT_EQ(result, "word_document");
}

TEST_F(HelperTest, StringToIconXlsFile)
{
  std::string result = Helper::string_to_icon("spreadsheet.xls");
  EXPECT_EQ(result, "excel_document");
}

TEST_F(HelperTest, StringToIconXlsxFile)
{
  std::string result = Helper::string_to_icon("spreadsheet.xlsx");
  EXPECT_EQ(result, "excel_document");
}

TEST_F(HelperTest, StringToIconUnknownExtension)
{
  std::string result = Helper::string_to_icon("file.unknown");
  EXPECT_EQ(result, "unknown_file");
}

TEST_F(HelperTest, StringToIconNoExtension)
{
  std::string result = Helper::string_to_icon("filename");
  EXPECT_EQ(result, "unknown_file");
}

TEST_F(HelperTest, StringToIconFullPath)
{
  std::string result = Helper::string_to_icon("/path/to/program.exe");
  EXPECT_EQ(result, "default_app_file");
}

TEST_F(HelperTest, StringToIconCaseInsensitive)
{
  std::string result = Helper::string_to_icon("PROGRAM.EXE");
  EXPECT_EQ(result, "default_app_file");
}

// Test get_folder_name function
TEST_F(HelperTest, GetFolderNameBasic)
{
  std::string prefix = "/home/user/.local/share/winegui/Prefixes/MyBottle";
  std::string result = Helper::get_folder_name(prefix);
  EXPECT_EQ(result, "MyBottle");
}

TEST_F(HelperTest, GetFolderNameWithTrailingSlash)
{
  std::string prefix = "/home/user/.local/share/winegui/Prefixes/MyBottle/";
  std::string result = Helper::get_folder_name(prefix);
  // Trailing slash should be handled gracefully
  EXPECT_EQ(result, "MyBottle");
}

TEST_F(HelperTest, GetFolderNameWithMultipleTrailingSlashes)
{
  std::string prefix = "/home/user/.local/share/winegui/Prefixes/MyBottle///";
  std::string result = Helper::get_folder_name(prefix);
  // Multiple trailing slashes should be handled
  EXPECT_EQ(result, "MyBottle");
}

TEST_F(HelperTest, GetFolderNameSingleLevel)
{
  std::string prefix = "MyBottle";
  std::string result = Helper::get_folder_name(prefix);
  // Single level returns "- Unknown -"
  EXPECT_EQ(result, "- Unknown -");
}

// Test log_level_to_winedebug_string function
TEST_F(HelperTest, LogLevelToWineDebugLevel0)
{
  std::string result = Helper::log_level_to_winedebug_string(0);
  EXPECT_EQ(result, "-all");
}

TEST_F(HelperTest, LogLevelToWineDebugLevel1)
{
  std::string result = Helper::log_level_to_winedebug_string(1);
  // Level 1 is default, returns empty string
  EXPECT_EQ(result, "");
}

TEST_F(HelperTest, LogLevelToWineDebugLevel2)
{
  std::string result = Helper::log_level_to_winedebug_string(2);
  EXPECT_EQ(result, "fixme-all");
}

TEST_F(HelperTest, LogLevelToWineDebugLevel3)
{
  std::string result = Helper::log_level_to_winedebug_string(3);
  EXPECT_EQ(result, "warn+all");
}

TEST_F(HelperTest, LogLevelToWineDebugLevel4)
{
  std::string result = Helper::log_level_to_winedebug_string(4);
  EXPECT_EQ(result, "+fps");
}

TEST_F(HelperTest, LogLevelToWineDebugInvalidLevel)
{
  std::string result = Helper::log_level_to_winedebug_string(99);
  EXPECT_EQ(result, "- Unknown Log Level -");
}

// Test is_default_wine_bottle function
TEST_F(HelperTest, IsDefaultWineBottleTrue)
{
  std::string home = Glib::get_home_dir();
  std::string default_wine = home + "/.wine";
  bool result = Helper::is_default_wine_bottle(default_wine);
  EXPECT_TRUE(result);
}

TEST_F(HelperTest, IsDefaultWineBottleTrueWithTrailingSlash)
{
  std::string home = Glib::get_home_dir();
  std::string default_wine = home + "/.wine/";
  bool result = Helper::is_default_wine_bottle(default_wine);
  // Trailing slash causes mismatch
  EXPECT_FALSE(result);
}

TEST_F(HelperTest, IsDefaultWineBottleFalse)
{
  std::string custom_bottle = "/home/user/.local/share/winegui/Prefixes/MyBottle";
  bool result = Helper::is_default_wine_bottle(custom_bottle);
  EXPECT_FALSE(result);
}

TEST_F(HelperTest, IsDefaultWineBottleFalseEmpty)
{
  bool result = Helper::is_default_wine_bottle("");
  EXPECT_FALSE(result);
}

// Test get_log_file_path function
TEST_F(HelperTest, GetLogFilePathBasic)
{
  std::string prefix = "/home/user/.wine";
  std::string result = Helper::get_log_file_path(prefix);
  EXPECT_EQ(result, "/home/user/.wine/winegui.log");
}

TEST_F(HelperTest, GetLogFilePathWithTrailingSlash)
{
  std::string prefix = "/home/user/.wine/";
  std::string result = Helper::get_log_file_path(prefix);
  EXPECT_EQ(result, "/home/user/.wine/winegui.log");
}

TEST_F(HelperTest, GetLogFilePathEmpty)
{
  std::string prefix = "";
  std::string result = Helper::get_log_file_path(prefix);
  EXPECT_EQ(result, "winegui.log");
}

// Test get_wine_executable_location function
TEST_F(HelperTest, GetWineExecutableLocationSystemDefaultsToWine)
{
  // System Wine defaults to the plain "wine" binary (it runs both 32-bit and 64-bit prefixes)
  std::string result = Helper::get_wine_executable_location(false, "");
  EXPECT_EQ(result, "wine");
  // And with no arguments at all
  EXPECT_EQ(Helper::get_wine_executable_location(), "wine");
}

TEST_F(HelperTest, GetWineExecutableLocationSystemOptInWine64)
{
  // With the opt-in set, system Wine returns "wine64" when a wine64 binary is on PATH, otherwise it
  // gracefully falls back to "wine". Both are valid depending on the test environment.
  std::string result = Helper::get_wine_executable_location(true, "");
  EXPECT_TRUE(result == "wine64" || result == "wine") << "unexpected: " << result;
}

TEST_F(HelperTest, GetWineExecutableLocationRunnerDefaultsToWine)
{
  // A runner with only a unified "wine" binary uses it for both the default and the wine64 opt-in
  // (the opt-in gracefully falls back to wine when no wine64 binary is present)
  std::string bin_dir = test_dir + "/runner/bin";
  fs::create_directories(bin_dir);
  std::ofstream wine_file(bin_dir + "/wine");
  wine_file << "fake";
  wine_file.close();

  EXPECT_EQ(Helper::get_wine_executable_location(false, bin_dir), bin_dir + "/wine");
  EXPECT_EQ(Helper::get_wine_executable_location(true, bin_dir), bin_dir + "/wine");
}

TEST_F(HelperTest, GetWineExecutableLocationWithTrailingSlash)
{
  std::string bin_dir = test_dir + "/runner-slash/bin";
  fs::create_directories(bin_dir);
  std::ofstream wine_file(bin_dir + "/wine");
  wine_file << "fake";
  wine_file.close();

  std::string result = Helper::get_wine_executable_location(true, bin_dir + "/");
  EXPECT_EQ(result, bin_dir + "/wine");
}

TEST_F(HelperTest, GetWineExecutableLocationRunnerFallsBackToWine64WhenNoWine)
{
  // Only when a runner ships no unified "wine" binary do we fall back to "wine64"
  std::string bin_dir = test_dir + "/wine64-only/bin";
  fs::create_directories(bin_dir);
  std::ofstream wine64_file(bin_dir + "/wine64");
  wine64_file << "fake";
  wine64_file.close();

  EXPECT_EQ(Helper::get_wine_executable_location(true, bin_dir), bin_dir + "/wine64");
  EXPECT_EQ(Helper::get_wine_executable_location(false, bin_dir), bin_dir + "/wine64");
}

TEST_F(HelperTest, GetWineExecutableLocationRunnerHonorsWine64OptInWhenPresent)
{
  // When a runner ships both binaries, the default uses "wine" (32-bit safe) but the wine64 opt-in
  // honors the user's choice and returns "wine64"
  std::string bin_dir = test_dir + "/classic-build/bin";
  fs::create_directories(bin_dir);
  std::ofstream wine_file(bin_dir + "/wine");
  wine_file << "fake";
  wine_file.close();
  std::ofstream wine64_file(bin_dir + "/wine64");
  wine64_file << "fake";
  wine64_file.close();

  EXPECT_EQ(Helper::get_wine_executable_location(false, bin_dir), bin_dir + "/wine");
  EXPECT_EQ(Helper::get_wine_executable_location(true, bin_dir), bin_dir + "/wine64");
}

// Test get_wineserver_executable_location function
TEST_F(HelperTest, GetWineserverExecutableLocationDefault)
{
  EXPECT_EQ(Helper::get_wineserver_executable_location(""), "wineserver");
}

class SplitWineTest : public HelperTest
{
protected:
  string bin;
  string lib32;
  string lib64;

  void SetUp() override
  {
    HelperTest::SetUp();
    bin = test_dir + "/system/bin";
    lib32 = test_dir + "/system/lib/i386-linux-gnu/wine";
    lib64 = test_dir + "/system/lib/x86_64-linux-gnu/wine";
    fs::remove(bin + "/wine");
    fs::remove(bin + "/wineserver");
    for (const string name : {"wine", "wine32", "wine64"})
    {
      write_executable(bin + "/" + name + "-stable", R"(#!/bin/sh
if [ "$1" = --version ]; then echo "wine-10.0"; exit 0; fi
echo "$0|$WINE|$WINELOADER|$WINESERVER|$WINEARCH|$*" > "$WINEPREFIX/trace"
)");
      fs::create_symlink(name + "-stable", bin + "/" + name);
    }
    for (const auto& lib : {lib32, lib64})
    {
      write_executable(lib + "/wine");
      write_executable(lib + "/wineserver", "#!/bin/sh\necho \"$0 $*\" > \"$WINEPREFIX/waited\"\n");
    }
  }
};

TEST_F(SplitWineTest, VersionCacheUsesResolvedLoaderAndServer)
{
  Helper::WineVersionCache cache;
  for (const string name : {"first", "second", "third"})
  {
    fs::create_directory(test_dir + "/" + name);
    std::ofstream(test_dir + "/" + name + "/system.reg") << "WINE REGISTRY Version 2\n#arch=win" << (name == "third" ? "64" : "32") << "\n";
  }
  write_executable(bin + "/wine32-stable", "#!/bin/sh\necho wine-10.1\n");
  EXPECT_EQ(Helper::get_wine_version(false, test_dir + "/first", "", &cache), "10.1");
  write_executable(bin + "/wine32-stable", "#!/bin/sh\necho wine-10.2\n");
  EXPECT_EQ(Helper::get_wine_version(false, test_dir + "/second", "", &cache), "10.1");
  EXPECT_EQ(Helper::get_wine_version(true, test_dir + "/third", "", &cache), "10.0");

  Helper::WineVersionCache next_refresh;
  EXPECT_EQ(Helper::get_wine_version(false, test_dir + "/first", "", &next_refresh), "10.2");
  // The same loader with a newly available public wineserver is a distinct pair.
  write_executable(bin + "/wineserver");
  EXPECT_EQ(Helper::get_wine_version(false, test_dir + "/first", "", &cache), "10.2");
  EXPECT_EQ(Helper::get_wine_version(true, test_dir + "/third", "", &cache), "10.0");
}

TEST_F(HelperTest, VersionCacheRetriesFailuresAndSeparatesCustomRunners)
{
  Helper::WineVersionCache cache;
  const auto first = test_dir + "/runner one/bin";
  const auto second = test_dir + "/runner two/bin";
  make_runner(first);
  make_runner(second);
  EXPECT_THROW(Helper::get_wine_version(false, "", first, &cache), std::runtime_error);
  EXPECT_TRUE(cache.empty());
  write_executable(first + "/wine", "#!/bin/sh\necho wine-9.0\n");
  write_executable(second + "/wine", "#!/bin/sh\necho wine-10.0\n");
  EXPECT_EQ(Helper::get_wine_version(false, "", first, &cache), "9.0");
  EXPECT_EQ(Helper::get_wine_version(false, "", second, &cache), "10.0");
}

TEST_F(HelperTest, VersionCacheLeavesGEProtonDetectionToTheRunnerDirectory)
{
  const auto proton = test_dir + "/GE-Proton11-3";
  make_runner(proton + "/files/bin");
  write_executable(proton + "/proton");
  std::ofstream(proton + "/toolmanifest.vdf") << "fake";
  Helper::WineVersionCache cache;
  EXPECT_EQ(Helper::get_wine_version(true, "", proton + "/files/bin", &cache), "11-3");
  EXPECT_TRUE(cache.empty());
}

TEST_F(SplitWineTest, SelectsMatchingPairForCreationLaunchShortcutsAndWait)
{
  for (auto bit : {BottleTypes::Bit::win32, BottleTypes::Bit::win64})
  {
    const string suffix = bit == BottleTypes::Bit::win32 ? "32" : "64";
    const string prefix = test_dir + "/Existing " + suffix;
    const string loader = bin + "/wine" + suffix;
    const string directory = suffix == "32" ? lib32 : lib64;
    const string server = directory + "/wineserver";
    const string expected = loader + "|" + loader + "|" + loader + "|" + server + "|";
    fs::create_directory(prefix);
    Helper::create_wine_bottle(false, prefix, bit, true);
    EXPECT_EQ(Glib::file_get_contents(prefix + "/trace"), expected + "win" + suffix + "|wineboot\n");
    std::ofstream(prefix + "/system.reg") << "WINE REGISTRY Version 2\n#arch=win" << suffix << "\n";
    EXPECT_EQ(Helper::get_windows_bitness(prefix), bit);
    EXPECT_EQ(Helper::get_wine_version(false, prefix), "10.0");
    Helper::run_program_under_wine(true, prefix, 1, "cmd", "");
    EXPECT_EQ(Glib::file_get_contents(prefix + "/trace"), expected + "|cmd\n");
    const auto args = desktop_arguments(Helper::build_desktop_exec_line(false, prefix, "", "notepad", {}));
    EXPECT_NE(std::find(args.begin(), args.end(), "WINE=" + loader), args.end());
    EXPECT_NE(std::find(args.begin(), args.end(), "WINESERVER=" + server), args.end());
    write_executable(Helper::get_winetricks_location(), "#!/bin/sh\necho \"$WINE|$WINESERVER|$WINE_BIN\"\n");
    EXPECT_EQ(Helper::run_program_under_wine(false, prefix, 1, "winetricks list-installed", ""), loader + "|" + server + "|" + directory + "/wine\n");
    EXPECT_EQ(Helper::wait_until_wineserver_is_terminated(prefix), WineServerWaitResult::Exited);
    EXPECT_EQ(Glib::file_get_contents(prefix + "/waited"), server + " -w\n");
  }
}

TEST_F(SplitWineTest, InitialConfigurationUsesRequestedBitnessBeforeRegistryIsReady)
{
  const auto prefix = test_dir + "/starting";
  const auto bit = BottleTypes::Bit::win32;
  fs::create_directory(prefix);
  write_executable(Helper::get_winetricks_location(), R"(#!/bin/sh
echo "$WINE|$WINESERVER|$WINEARCH|$*" >> "$WINEPREFIX/setup"
)");
  Helper::create_wine_bottle(false, prefix, bit, true);
  ASSERT_FALSE(fs::exists(prefix + "/system.reg"));
  Helper::set_windows_version(prefix, BottleTypes::Windows::Windows95, false, "", bit);
  std::ofstream(prefix + "/system.reg") << "WINE REGISTRY Version 2\n";
  Helper::set_virtual_desktop(prefix, "1024x768", false, "", bit);
  Helper::set_audio_driver(prefix, BottleTypes::AudioDriver::pulseaudio, false, "", bit);

  const string pair = bin + "/wine32|" + lib32 + "/wineserver|win32|";
  EXPECT_EQ(Glib::file_get_contents(prefix + "/setup"), pair + "win95\n" + pair + "vd=1024x768\n" + pair + "sound=pulse\n");
  EXPECT_EQ(Helper::wait_until_wineserver_is_terminated(prefix, "", Helper::WineServerTimeout, bit), WineServerWaitResult::Exited);
  EXPECT_EQ(Glib::file_get_contents(prefix + "/waited"), lib32 + "/wineserver -w\n");
}

TEST_F(SplitWineTest, FailedCreationPassesArchitectureToPublicServerDuringCleanup)
{
  const auto prefix = test_dir + "/failed";
  write_executable(bin + "/wineserver", "#!/bin/sh\necho \"$WINEARCH $*\" > \"$WINEPREFIX/../cleanup\"\n");
  auto fail = [] { throw std::runtime_error("setup failed"); };
  EXPECT_THROW(Helper::initialize_machine_folder(prefix, fail, "", BottleTypes::Bit::win32), std::runtime_error);
  EXPECT_EQ(Glib::file_get_contents(test_dir + "/cleanup"), "win32 -w\n");
  EXPECT_FALSE(fs::exists(prefix));
}

TEST_F(SplitWineTest, FollowsPathAliasToDistributionLauncher)
{
  const auto alias = test_dir + "/aliases";
  fs::create_directory(alias);
  fs::create_symlink(bin + "/wine", alias + "/wine");
  write_executable(alias + "/wineserver");
  ScopedPath path(alias + ":" + bin);
  const auto environment = Helper::build_runner_environment(false, "", BottleTypes::Bit::win32);
  EXPECT_TRUE(environment.contains("WINE='" + bin + "/wine32'"));
  EXPECT_TRUE(environment.contains("WINESERVER='" + lib32 + "/wineserver'"));
}

TEST_F(SplitWineTest, PublicServerTakesPrecedenceWithoutChangingLoader)
{
  write_executable(bin + "/wineserver");
  const auto environment = Helper::build_runner_environment(false, "", BottleTypes::Bit::win32);
  EXPECT_TRUE(environment.contains("WINE='" + bin + "/wine32'"));
  EXPECT_TRUE(environment.contains("WINESERVER='" + bin + "/wineserver'"));
}

TEST_F(SplitWineTest, MissingWine32OnlyBlocksNative32BitMachines)
{
  fs::remove(bin + "/wine32");
  fs::remove_all(lib32);
  EXPECT_NO_THROW(Helper::build_runner_environment(false, "", BottleTypes::Bit::win64));
  try
  {
    Helper::build_runner_environment(false, "", BottleTypes::Bit::win32);
    FAIL() << "Wine64 cannot open this prefix";
  }
  catch (const std::runtime_error& error)
  {
    EXPECT_TRUE(string(error.what()).contains("wine32:i386"));
  }
}

TEST_F(SplitWineTest, NeverSubstitutesAnotherServer)
{
  fs::permissions(lib32 + "/wineserver", fs::perms::owner_read);
  EXPECT_THROW(Helper::build_runner_environment(false, "", BottleTypes::Bit::win32), std::runtime_error);
  fs::remove(bin + "/wine");
  write_executable(bin + "/wine");
  EXPECT_THROW(Helper::build_runner_environment(false, "", BottleTypes::Bit::win64), std::runtime_error);
}

TEST_F(HelperTest, TraditionalSystemWineUsesPublicServerAndHonoursPreference)
{
  const auto bin = test_dir + "/system/bin";
  write_executable(bin + "/wine64");
  EXPECT_TRUE(Helper::build_runner_environment(false, "", BottleTypes::Bit::win64).contains("WINE='" + bin + "/wine'"));
  EXPECT_TRUE(Helper::build_runner_environment(true, "", BottleTypes::Bit::win64).contains("WINE='" + bin + "/wine64'"));
  const auto native32 = Helper::build_runner_environment(true, "", BottleTypes::Bit::win32);
  EXPECT_TRUE(native32.contains("WINE='" + bin + "/wine'"));
  EXPECT_TRUE(native32.contains("WINESERVER='" + bin + "/wineserver'"));
}

TEST_F(HelperTest, ReadsArchitectureFromRegistryHeadersOnly)
{
  std::ofstream(test_dir + "/user.reg") << "#arch=win32\n";
  EXPECT_EQ(Helper::get_windows_bitness(test_dir), BottleTypes::Bit::win32);
  std::ofstream(test_dir + "/system.reg") << "#arch=win64\n";
  EXPECT_EQ(Helper::get_windows_bitness(test_dir), BottleTypes::Bit::win64);
  std::ofstream(test_dir + "/system.reg") << "#arch=bad\n";
  EXPECT_THROW(Helper::get_windows_bitness(test_dir), std::runtime_error);
  std::ofstream(test_dir + "/system.reg") << "[Key]\n#arch=win64\n";
  EXPECT_EQ(Helper::get_windows_bitness(test_dir), BottleTypes::Bit::win32);
  fs::remove(test_dir + "/user.reg");
  EXPECT_THROW(Helper::get_windows_bitness(test_dir), std::runtime_error);
}

TEST_F(HelperTest, GetWineserverExecutableLocationCustomPath)
{
  std::string bin_dir = test_dir + "/runner/bin";
  fs::create_directories(bin_dir);
  std::ofstream wineserver_file(bin_dir + "/wineserver");
  wineserver_file << "fake";
  wineserver_file.close();
  fs::permissions(bin_dir + "/wineserver", fs::perms::owner_all);

  EXPECT_EQ(Helper::get_wineserver_executable_location(bin_dir), bin_dir + "/wineserver");
}

TEST_F(HelperTest, GetWineserverExecutableLocationCustomPathWithoutWineserver)
{
  // A broken custom installation must never select the system wineserver
  std::string bin_dir = test_dir + "/runner-no-server/bin";
  fs::create_directories(bin_dir);
  EXPECT_THROW(Helper::get_wineserver_executable_location(bin_dir), std::runtime_error);
}

// Test get_c_letter_drive function
TEST_F(HelperTest, GetCLetterDriveSuccess)
{
  // Create a mock Wine prefix structure
  std::string prefix = test_dir + "/test_prefix";
  std::string dosdevices = prefix + "/dosdevices";
  std::string c_drive = dosdevices + "/c:";

  fs::create_directories(c_drive);

  std::string result = Helper::get_c_letter_drive(prefix);
  EXPECT_EQ(result, c_drive);
}

TEST_F(HelperTest, GetCLetterDriveNonExistentPrefix)
{
  std::string prefix = test_dir + "/non_existent_prefix";
  EXPECT_THROW(Helper::get_c_letter_drive(prefix), std::runtime_error);
}

TEST_F(HelperTest, GetCLetterDriveMissingDosdevices)
{
  std::string prefix = test_dir + "/incomplete_prefix";
  fs::create_directories(prefix);

  // Don't create dosdevices/c: directory
  EXPECT_THROW(Helper::get_c_letter_drive(prefix), std::runtime_error);
}

// Test get_image_location function
TEST_F(HelperTest, GetImageLocationNotFound)
{
  // Test with a filename that doesn't exist
  std::string result = Helper::get_image_location("nonexistent_image.png");
  // Should return empty string when not found
  EXPECT_EQ(result, "");
}

TEST_F(HelperTest, GetImageLocationExistingFile)
{
  // Test with an actual existing image file from the project
  std::string result = Helper::get_image_location("ready.png");
  // Should find the file in ../images or ../../images relative paths
  EXPECT_FALSE(result.empty());
  EXPECT_TRUE(result.find("ready.png") != std::string::npos);
}

// Test build_desktop_exec_line function

TEST_F(HelperTest, DesktopLaunchPreservesSelectedInstallationAndArguments)
{
  const std::string bin = test_dir + "/runner with spaces/bin";
  make_runner(bin);
  write_executable(bin + "/wine64");
  for (bool prefer64 : {false, true})
  {
    for (const std::string command : {"notepad", "/some path/game.exe", "C:\\Games\\game.exe"})
    {
      auto args = desktop_arguments(Helper::build_desktop_exec_line(prefer64, "/a prefix", bin, command, {{"TEST", "value with spaces"}}));
      EXPECT_NE(std::find(args.begin(), args.end(), "WINE=" + bin + (prefer64 ? "/wine64" : "/wine")), args.end());
      EXPECT_NE(std::find(args.begin(), args.end(), "WINESERVER=" + bin + "/wineserver"), args.end());
      EXPECT_NE(std::find(args.begin(), args.end(), "WINEPREFIX=/a prefix"), args.end());
      EXPECT_NE(std::find(args.begin(), args.end(), "TEST=value with spaces"), args.end());
      EXPECT_EQ(args.back(), command);
    }
  }
}

TEST_F(HelperTest, BuildWineLaunchCommandUsesStartForApplications)
{
  EXPECT_EQ(Glib::shell_parse_argv(Helper::build_wine_launch_command("/a path/game.exe")),
            (std::vector<std::string>{"start", "/unix", "/a path/game.exe"}));
  EXPECT_EQ(Glib::shell_parse_argv(Helper::build_wine_launch_command("notepad")), (std::vector<std::string>{"start", "notepad"}));
}

TEST_F(HelperTest, BuildWineLaunchCommandAlwaysUsesMsiExecForInstallers)
{
  EXPECT_EQ(Glib::shell_parse_argv(Helper::build_wine_launch_command("/a path/setup.msi", true)),
            (std::vector<std::string>{"msiexec", "/i", "/a path/setup.msi"}));
}

TEST_F(HelperTest, BuildDesktopExecLineWinetricks)
{
  auto args = desktop_arguments(Helper::build_desktop_exec_line(false, "/a prefix", "", Helper::get_winetricks_location() + " --gui -q"));
  EXPECT_EQ(args.back(), "-q");
  EXPECT_NE(std::find(args.begin(), args.end(), Helper::get_winetricks_location()), args.end());
  EXPECT_NE(std::find(args.begin(), args.end(), "WINE=" + test_dir + "/system/bin/wine"), args.end());
  EXPECT_NE(std::find(args.begin(), args.end(), "WINESERVER=" + test_dir + "/system/bin/wineserver"), args.end());
}

TEST_F(HelperTest, WinetricksLauncherResolvesTheScriptAfterDownload)
{
  const auto script = Helper::get_winetricks_location();
  const std::string command = "winetricks --gui -q";
  fs::remove(script);
  EXPECT_THROW(Helper::build_desktop_exec_line(false, test_dir, "", command), std::runtime_error);
  write_executable(script, "#!/bin/sh\necho ready\n");
  const auto args = desktop_arguments(Helper::build_desktop_exec_line(false, test_dir, "", command));
  EXPECT_NE(std::find(args.begin(), args.end(), script), args.end());
  EXPECT_EQ(Helper::run_program_under_wine(false, test_dir, 1, command), "ready\n");
}

TEST_F(HelperTest, BuildRunnerCommandUsesUmuForGEProton)
{
  std::string runner_dir = test_dir + "/GE Proton11-3";
  std::string bin_dir = runner_dir + "/files/bin";
  fs::create_directories(bin_dir);
  std::ofstream(bin_dir + "/wine") << "fake";
  std::ofstream(runner_dir + "/proton") << "fake";
  std::ofstream(runner_dir + "/toolmanifest.vdf") << "fake";

  std::string managed_launcher = Helper::get_umu_executable_location();
  EXPECT_TRUE(Helper::is_geproton_runner(bin_dir));
  EXPECT_EQ(Helper::build_runner_command(false, bin_dir, "start /unix \"game.exe\""), "env -u WINE -u WINESERVER -u WINELOADER PROTONPATH='" +
                                                                                          runner_dir + "' PROTON_VERB=run '" + managed_launcher +
                                                                                          "' start /unix \"game.exe\"");
  EXPECT_EQ(Helper::build_winetricks_command(bin_dir, "corefonts"),
            "env -u WINE -u WINESERVER -u WINELOADER PROTONPATH='" + runner_dir + "' '" + managed_launcher + "' winetricks corefonts");
  EXPECT_THROW(Helper::get_wine_executable_location(false, bin_dir), std::runtime_error);
  EXPECT_THROW(Helper::get_wineserver_executable_location(bin_dir), std::runtime_error);
}

TEST_F(HelperTest, FormatCpuListUsesFirstPermittedLogicalCpus)
{
  EXPECT_EQ(Helper::format_cpu_list({2, 4, 5, 6, 9}, 4), "2,4-6");
  EXPECT_EQ(Helper::format_cpu_list({3, 7}, 99), "3,7");
  EXPECT_EQ(Helper::format_cpu_list({3, 7}, 0), "");
  EXPECT_THROW(Helper::format_cpu_list({}, 1), std::runtime_error);
}

TEST_F(HelperTest, ApplyCpuCoreLimitWrapsTheRunner)
{
  const std::string command = "env PROTONPATH='/runner' umu-run game.exe";
  EXPECT_EQ(Helper::apply_cpu_core_limit(command, 0), command);

  const std::string limited = Helper::apply_cpu_core_limit(command, 1);
  EXPECT_NE(limited.find("taskset' --cpu-list '"), std::string::npos);
  EXPECT_LT(limited.find("taskset' --cpu-list"), limited.find("env PROTONPATH"));
  EXPECT_TRUE(limited.ends_with(command));
}

TEST_F(HelperTest, FullCpuCountIsNotAnEffectiveLimit)
{
  const int allowed_cpu_count = static_cast<int>(Helper::get_allowed_cpu_ids().size());
  ASSERT_GT(allowed_cpu_count, 0);
  EXPECT_EQ(Helper::get_effective_cpu_core_limit(0), 0);
  if (allowed_cpu_count > 1)
  {
    EXPECT_EQ(Helper::get_effective_cpu_core_limit(allowed_cpu_count - 1), allowed_cpu_count - 1);
    EXPECT_NE(Helper::apply_cpu_core_limit("wine game.exe", allowed_cpu_count - 1).find("taskset"), std::string::npos);
  }
  EXPECT_EQ(Helper::get_effective_cpu_core_limit(allowed_cpu_count), 0);
  EXPECT_EQ(Helper::get_effective_cpu_core_limit(allowed_cpu_count + 1), 0);
  EXPECT_EQ(Helper::apply_cpu_core_limit("wine game.exe", allowed_cpu_count), "wine game.exe");
}

TEST_F(HelperTest, DesktopLaunchUsesStartWhenCpuLimitIncludesEveryPermittedCpu)
{
  const int allowed_cpu_count = static_cast<int>(Helper::get_allowed_cpu_ids().size());
  ASSERT_GT(allowed_cpu_count, 0);
  const std::string result = Helper::build_desktop_exec_line(false, "/home/user/.wine", "", "notepad", {}, allowed_cpu_count);
  EXPECT_EQ(desktop_arguments(result).back(), "notepad");
  EXPECT_EQ(result.find("taskset"), std::string::npos);
}

TEST_F(HelperTest, ApplyCpuCoreLimitFailsClosedWithoutTaskset)
{
  ScopedPath path_without_taskset(test_dir);
  EXPECT_THROW(Helper::apply_cpu_core_limit("wine notepad", 1), std::runtime_error);
  EXPECT_EQ(Helper::apply_cpu_core_limit("wine notepad", 0), "wine notepad");
}

TEST_F(HelperTest, BuildDesktopExecLineAppliesCpuLimitBeforeRegularWine)
{
  const std::string result = Helper::build_desktop_exec_line(false, "/home/user/.wine", "", "notepad", {}, 1);
  EXPECT_NE(result.find("taskset\" \"--cpu-list\" \""), std::string::npos);
  EXPECT_LT(result.find("taskset\" \"--cpu-list"), result.find("\"start\" \"notepad\""));

  const std::string unix_result = Helper::build_desktop_exec_line(false, "/home/user/.wine", "", "/home/user/Games/game.exe", {}, 1);
  EXPECT_LT(unix_result.find("taskset\" \"--cpu-list"), unix_result.find("\"start\" \"/unix\" \"/home/user/Games/game.exe\""));
}

TEST_F(HelperTest, RunProgramUnderWineAppliesExplicitCpuLimit)
{
  const std::string prefix = test_dir + "/limited-prefix";
  const std::string bin_dir = test_dir + "/limited-runner/bin";
  fs::create_directories(prefix);
  make_runner(bin_dir);
  std::ofstream(bin_dir + "/wine") << "#!/bin/sh\ntaskset -pc $$\n";
  fs::permissions(bin_dir + "/wine", fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write);

  int exit_code = -1;
  const std::string output = Helper::run_program_under_wine(false, prefix, 1, "notepad", "", {}, false, true, bin_dir, &exit_code, 1);
  EXPECT_EQ(exit_code, 0);
  EXPECT_NE(output.find("current affinity list:"), std::string::npos);
  EXPECT_EQ(output.find(','), std::string::npos);
  EXPECT_EQ(output.find('-'), std::string::npos);
}

static std::string launch_and_wait(const std::string& prefix, const std::string& bin, bool logging = false)
{
  using namespace std::chrono_literals;
  auto result = std::make_shared<std::optional<std::string>>();
  const auto started = std::chrono::steady_clock::now();
  Helper::launch_program_under_wine(false, prefix, 1, "start winecfg", "", {}, logging, logging, bin, 0,
                                    [result](const std::string& error) { *result = error; });
  EXPECT_LT(std::chrono::steady_clock::now() - started, 500ms);
  while (!*result && std::chrono::steady_clock::now() - started < 5s)
  {
    g_main_context_iteration(nullptr, false);
    std::this_thread::sleep_for(10ms);
  }
  EXPECT_TRUE(result->has_value());
  return result->value_or("No launcher exit notification");
}

TEST_F(HelperTest, DetachedWineLaunchReportsImmediateFailureWithoutLogging)
{
  const std::string bin = test_dir + "/runner/bin";
  make_runner(bin);
  write_executable(bin + "/wine", "#!/bin/sh\necho 'Wine rejected the prefix' >&2\nexit 1\n");
  EXPECT_EQ(launch_and_wait(test_dir, bin), "The Wine launcher exited with code 1.");
  EXPECT_FALSE(fs::exists(Helper::get_log_file_path(test_dir)));
}

TEST_F(HelperTest, DetachedWineLaunchReportsImmediateFailureAndKeepsLog)
{
  const std::string bin = test_dir + "/runner/bin";
  make_runner(bin);
  write_executable(bin + "/wine", "#!/bin/sh\necho 'Wine rejected the prefix' >&2\nexit 7\n");
  EXPECT_EQ(launch_and_wait(test_dir, bin, true), "The Wine launcher exited with code 7.");
  EXPECT_EQ(Glib::file_get_contents(Helper::get_log_file_path(test_dir)), "Wine rejected the prefix\n");
}

TEST_F(HelperTest, LongRunningLauncherIsReapedWithoutWaitingForTheGame)
{
  const std::string bin = test_dir + "/runner/bin";
  make_runner(bin);
  write_executable(bin + "/wine", "#!/bin/sh\nexec sleep 2\n");

  EXPECT_TRUE(launch_and_wait(test_dir, bin).empty());
  EXPECT_TRUE(Glib::file_get_contents("/proc/self/task/" + std::to_string(getpid()) + "/children").empty());
}

TEST_F(HelperTest, DelayedLauncherFailureIsNotReportedAsSuccess)
{
  const std::string bin = test_dir + "/runner/bin";
  make_runner(bin);
  write_executable(bin + "/wine", "#!/bin/sh\nsleep 1.4\nexit 42\n");
  EXPECT_EQ(launch_and_wait(test_dir, bin), "The Wine launcher exited with code 42.");
}

TEST_F(HelperTest, DetachedWineLaunchDoesNotWaitForDescendantPipes)
{
  const std::string prefix = test_dir + "/detached-prefix";
  const std::string bin_dir = test_dir + "/detached-runner/bin";
  fs::create_directories(prefix);
  make_runner(bin_dir);
  std::ofstream(bin_dir + "/wine") << "#!/bin/sh\nsleep 2 &\nexit 0\n";
  fs::permissions(bin_dir + "/wine", fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write);

  const auto started = std::chrono::steady_clock::now();
  Helper::launch_program_under_wine(false, prefix, 1, "start notepad", "", {}, false, true, bin_dir);
  const auto elapsed = std::chrono::steady_clock::now() - started;
  EXPECT_LT(elapsed, std::chrono::milliseconds(500));

  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::ifstream children("/proc/self/task/" + std::to_string(getpid()) + "/children");
  std::string child_pids;
  std::getline(children, child_pids);
  EXPECT_TRUE(child_pids.empty());
}

TEST_F(HelperTest, DetachedWineLaunchWritesDirectlyToBottleLogAndAppliesCpuLimit)
{
  const std::string prefix = test_dir + "/logging-prefix";
  const std::string bin_dir = test_dir + "/logging-runner/bin";
  fs::create_directories(prefix);
  make_runner(bin_dir);
  std::ofstream(bin_dir + "/wine") << "#!/bin/sh\ntaskset -pc $$\necho standard-output\necho standard-error >&2\n";
  fs::permissions(bin_dir + "/wine", fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write);

  Helper::launch_program_under_wine(false, prefix, 1, "start notepad", "", {}, true, true, bin_dir, 1);
  const std::string log_path = Helper::get_log_file_path(prefix);
  std::string output;
  for (int attempt = 0; attempt < 20; ++attempt)
  {
    if (fs::exists(log_path))
      output = Glib::file_get_contents(log_path);
    if (output.contains("standard-error"))
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }

  ASSERT_TRUE(fs::exists(log_path));
  EXPECT_NE(output.find("current affinity list:"), std::string::npos);
  EXPECT_TRUE(output.contains("standard-output"));
  EXPECT_TRUE(output.contains("standard-error"));
}

TEST_F(HelperTest, WineServerWaitTimesOutAndReapsItsChild)
{
  const std::string prefix = test_dir + "/wait-prefix";
  const std::string bin_dir = test_dir + "/wait-runner/bin";
  fs::create_directories(prefix);
  fs::create_directories(bin_dir);
  std::ofstream(bin_dir + "/wineserver") << "#!/bin/sh\nsleep 5\n";
  fs::permissions(bin_dir + "/wineserver", fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write);

  const auto started = std::chrono::steady_clock::now();
  EXPECT_EQ(Helper::wait_until_wineserver_is_terminated(prefix, bin_dir, std::chrono::milliseconds(50)), WineServerWaitResult::TimedOut);
  EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(1));
  EXPECT_EQ(waitpid(-1, nullptr, WNOHANG), -1);
}

TEST_F(HelperTest, DetectsRunningWineApplicationButIgnoresBackgroundServices)
{
  const std::string prefix = test_dir + "/active-prefix";
  const pid_t service_pid = fork();
  ASSERT_GE(service_pid, 0);
  if (service_pid == 0)
  {
    setenv("WINEPREFIX", prefix.c_str(), 1);
    execl("/bin/sleep", "services.exe", "5", static_cast<char*>(nullptr));
    _exit(127);
  }

  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  EXPECT_FALSE(Helper::has_running_wine_application(prefix));
  EXPECT_FALSE(Helper::running_prefixes().contains(prefix));

  const pid_t child_pid = fork();
  ASSERT_GE(child_pid, 0);
  if (child_pid == 0)
  {
    setenv("WINEPREFIX", prefix.c_str(), 1);
    execl("/bin/sleep", "game.exe", "5", static_cast<char*>(nullptr));
    _exit(127);
  }

  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  EXPECT_TRUE(Helper::has_running_wine_application(prefix));
  EXPECT_TRUE(Helper::running_prefixes().contains(prefix));
  EXPECT_FALSE(Helper::has_running_wine_application(test_dir + "/inactive-prefix"));
  kill(child_pid, SIGTERM);
  ASSERT_EQ(waitpid(child_pid, nullptr, 0), child_pid);
  kill(service_pid, SIGTERM);
  ASSERT_EQ(waitpid(service_pid, nullptr, 0), service_pid);
}

TEST_F(HelperTest, ManagedComponentPathUsesXdgDataDirectory)
{
  EXPECT_EQ(Helper::get_umu_executable_location(), fs::path(Glib::get_user_data_dir()).append("winegui/umu/umu-run").string());
}

TEST_F(HelperTest, PrepareDxvkTestForGEProtonStagesCompletePayloadInUserDataDirectory)
{
  const fs::path source_dir = fs::path(test_dir) / "installed-apps";
  fs::create_directories(source_dir);
  const std::array<const char*, 4> payload{"d3d11-triangle.exe", "d3d11.dll", "d3dcompiler_47.dll", "dxgi.dll"};
  for (const char* filename : payload)
    std::ofstream(source_dir / filename) << "payload-" << filename;

  const fs::path staged_executable = Helper::prepare_dxvk_test_for_geproton((source_dir / "d3d11-triangle.exe").string());
  const fs::path expected_directory = fs::path(Glib::get_user_data_dir()) / "winegui" / "apps" / "dxvk-test";
  EXPECT_EQ(staged_executable, expected_directory / "d3d11-triangle.exe");
  for (const char* filename : payload)
  {
    std::ifstream staged_file(expected_directory / filename);
    const std::string contents((std::istreambuf_iterator<char>(staged_file)), std::istreambuf_iterator<char>());
    EXPECT_EQ(contents, std::string("payload-") + filename);
  }
}

TEST_F(HelperTest, PrepareDxvkTestForGEProtonRejectsIncompletePayload)
{
  const fs::path source_dir = fs::path(test_dir) / "incomplete-apps";
  fs::create_directories(source_dir);
  std::ofstream(source_dir / "d3d11-triangle.exe") << "test";

  EXPECT_THROW(Helper::prepare_dxvk_test_for_geproton((source_dir / "d3d11-triangle.exe").string()), std::runtime_error);
}

TEST_F(HelperTest, BuildDesktopExecLineUsesUmuForGEProton)
{
  std::string runner_dir = test_dir + "/GE-Proton11-3";
  std::string bin_dir = runner_dir + "/files/bin";
  fs::create_directories(bin_dir);
  std::ofstream(bin_dir + "/wine") << "fake";
  std::ofstream(runner_dir + "/proton") << "fake";
  std::ofstream(runner_dir + "/toolmanifest.vdf") << "fake";
  std::string prefix = test_dir + "/My Prefix";
  fs::create_directories(prefix);
  std::ofstream(prefix + "/user.reg") << "WINE REGISTRY Version 2\n#arch=win64\n";

  std::string result = Helper::build_desktop_exec_line(false, prefix, bin_dir, prefix + "/game.exe");
  auto args = desktop_arguments(result);
  EXPECT_NE(std::find(args.begin(), args.end(), "PROTONPATH=" + runner_dir), args.end());
  EXPECT_NE(std::find(args.begin(), args.end(), Helper::get_umu_executable_location()), args.end());
  EXPECT_EQ(args.back(), prefix + "/game.exe");
  result = Helper::build_desktop_exec_line(false, prefix, bin_dir, prefix + "/game.exe", {}, 1);
  EXPECT_NE(result.find("taskset"), std::string::npos);
  EXPECT_EQ(desktop_arguments(result).back(), prefix + "/game.exe");
}

TEST_F(HelperTest, RunProgramUnderWineUsesUmuEnvironmentForGEProton)
{
  std::string runner_dir = test_dir + "/GE Proton;11-3";
  std::string bin_dir = runner_dir + "/files/bin";
  fs::create_directories(bin_dir);
  std::ofstream(bin_dir + "/wine") << "fake";
  std::ofstream(runner_dir + "/proton") << "fake";
  std::ofstream(runner_dir + "/toolmanifest.vdf") << "fake";

  std::string prefix = test_dir + "/Prefix With Spaces";
  fs::create_directories(prefix);
  std::ofstream(prefix + "/user.reg") << "WINE REGISTRY Version 2\n#arch=win64\n";

  std::string fake_umu = Helper::get_umu_executable_location();
  fs::create_directories(fs::path(fake_umu).parent_path());
  std::ofstream(fake_umu) << "#!/bin/sh\n"
                             "printf "
                             "'WINEPREFIX=%s\\nPROTONPATH=%s\\nPROTON_VERB=%s\\nGAMEID=%s\\nSTORE=%s\\nARGS=%s\\n' "
                             "\"$WINEPREFIX\" \"$PROTONPATH\" \"$PROTON_VERB\" \"$GAMEID\" \"$STORE\" \"$*\"\n";
  fs::permissions(fake_umu, fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write);

  int exit_code = -1;
  const std::string game_command = Helper::build_wine_launch_command("C:\\Games\\game.exe");
  std::string output = Helper::run_program_under_wine(false, prefix, 1, game_command, "", {{"GAMEID", "umu-example"}, {"STORE", "gog"}}, false, true,
                                                      bin_dir, &exit_code);
  EXPECT_EQ(exit_code, 0);
  EXPECT_TRUE(output.contains("WINEPREFIX=" + prefix));
  EXPECT_TRUE(output.contains("PROTONPATH=" + runner_dir));
  EXPECT_TRUE(output.contains("GAMEID=umu-example"));
  EXPECT_TRUE(output.contains("STORE=gog"));
  EXPECT_TRUE(output.contains("PROTON_VERB=run"));
  EXPECT_TRUE(output.contains("ARGS=start C:\\Games\\game.exe"));

  output = Helper::run_program_under_wine(false, prefix, 1, "winetricks corefonts", "", {}, false, true, bin_dir, &exit_code);
  EXPECT_EQ(exit_code, 0);
  EXPECT_TRUE(output.contains("PROTON_VERB="));
  EXPECT_FALSE(output.contains("PROTON_VERB=runinprefix"));
  EXPECT_TRUE(output.contains("ARGS=winetricks corefonts"));
}

TEST_F(HelperTest, GEProtonSecondLaunchDoesNotWaitForActiveProcess)
{
  std::string runner_dir = test_dir + "/GE-Proton11-3";
  std::string bin_dir = runner_dir + "/files/bin";
  fs::create_directories(bin_dir);
  std::ofstream(bin_dir + "/wine") << "fake";
  std::ofstream(runner_dir + "/proton") << "fake";
  std::ofstream(runner_dir + "/toolmanifest.vdf") << "fake";
  std::string prefix = test_dir + "/Win64 Prefix";
  fs::create_directories(prefix);
  std::ofstream(prefix + "/user.reg") << "WINE REGISTRY Version 2\n#arch=win64\n";

  std::string active_marker = test_dir + "/active";
  std::string fake_umu = Helper::get_umu_executable_location();
  fs::create_directories(fs::path(fake_umu).parent_path());
  std::ofstream(fake_umu) << "#!/bin/sh\n"
                             "if [ \"$1\" = hold.exe ]; then touch \""
                          << active_marker << "\"; sleep 1; rm -f \"" << active_marker
                          << "\"; fi\n"
                             "printf 'PROTON_VERB=%s ARGS=%s\\n' \"$PROTON_VERB\" \"$*\"\n";
  fs::permissions(fake_umu, fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write);

  std::thread first([&]() { Helper::run_program_under_wine(false, prefix, 1, "hold.exe", "", {}, false, true, bin_dir); });
  for (int attempts = 0; attempts < 100 && !fs::exists(active_marker); ++attempts)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  ASSERT_TRUE(fs::exists(active_marker));

  const auto started = std::chrono::steady_clock::now();
  int exit_code = -1;
  const std::string output = Helper::run_program_under_wine(false, prefix, 1, "second.exe", "", {}, false, true, bin_dir, &exit_code);
  const auto elapsed = std::chrono::steady_clock::now() - started;
  first.join();

  EXPECT_EQ(exit_code, 0);
  EXPECT_LT(elapsed, std::chrono::milliseconds(500));
  EXPECT_TRUE(output.contains("PROTON_VERB=run"));
  EXPECT_TRUE(output.contains("ARGS=second.exe"));
}

TEST_F(HelperTest, CreateWin64WineBottleInitializesGEProtonThroughUmu)
{
  std::string runner_dir = test_dir + "/GE-Proton11-3";
  std::string bin_dir = runner_dir + "/files/bin";
  fs::create_directories(bin_dir);
  std::ofstream(bin_dir + "/wine") << "fake";
  std::ofstream(runner_dir + "/proton") << "fake";
  std::ofstream(runner_dir + "/toolmanifest.vdf") << "fake";

  std::string log_file = test_dir + "/umu-prefix.log";
  std::string fake_umu = Helper::get_umu_executable_location();
  fs::create_directories(fs::path(fake_umu).parent_path());
  std::ofstream(fake_umu) << "#!/bin/sh\n"
                             "printf 'WINEPREFIX=%s\\nWINEARCH=%s\\nPROTONPATH=%s\\nARGC=%s\\nARG1=%s\\n' "
                             "\"$WINEPREFIX\" \"$WINEARCH\" \"$PROTONPATH\" \"$#\" \"$1\" > \""
                          << log_file << "\"\n";
  fs::permissions(fake_umu, fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write);

  std::string prefix = test_dir + "/New Prefix";
  EXPECT_NO_THROW(Helper::create_wine_bottle(false, prefix, BottleTypes::Bit::win64, false, bin_dir));

  std::ifstream log(log_file);
  std::string contents((std::istreambuf_iterator<char>(log)), std::istreambuf_iterator<char>());
  EXPECT_TRUE(contents.contains("WINEPREFIX=" + prefix));
  EXPECT_TRUE(contents.contains("WINEARCH=win64"));
  EXPECT_TRUE(contents.contains("PROTONPATH=" + runner_dir));
  EXPECT_TRUE(contents.contains("ARGC=1"));
  EXPECT_TRUE(contents.contains("ARG1=\n"));
}

TEST_F(HelperTest, CreateWin32WineBottleRejectsGEProtonWithoutRunningEmbeddedWine)
{
  std::string runner_dir = test_dir + "/GE-Proton11-3";
  std::string bin_dir = runner_dir + "/files/bin";
  fs::create_directories(bin_dir);
  std::ofstream(runner_dir + "/proton") << "fake";
  std::ofstream(runner_dir + "/toolmanifest.vdf") << "fake";

  std::string log_file = test_dir + "/wine-prefix.log";
  std::string fake_wine = bin_dir + "/wine";
  std::ofstream(fake_wine) << "#!/bin/sh\n"
                              "printf 'WINEPREFIX=%s\\nWINEARCH=%s\\nARGS=%s\\n' \"$WINEPREFIX\" \"$WINEARCH\" \"$*\" > \""
                           << log_file << "\"\n";
  fs::permissions(fake_wine, fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write);

  std::string prefix = test_dir + "/New Win32 Prefix";
  std::string message;
  try
  {
    Helper::create_wine_bottle(false, prefix, BottleTypes::Bit::win32, false, bin_dir);
  }
  catch (const std::runtime_error& error)
  {
    message = error.what();
  }
  EXPECT_TRUE(message.contains("supports only 64-bit"));
  EXPECT_TRUE(message.contains("regular Wine runner"));
  EXPECT_FALSE(fs::exists(log_file));
  EXPECT_FALSE(fs::exists(Helper::get_umu_executable_location()));
}

TEST_F(HelperTest, RunProgramUnderWineRejectsWin32GEProtonBottle)
{
  std::string runner_dir = test_dir + "/GE-Proton11-3";
  std::string bin_dir = runner_dir + "/files/bin";
  fs::create_directories(bin_dir);
  std::ofstream(runner_dir + "/proton") << "fake";
  std::ofstream(runner_dir + "/toolmanifest.vdf") << "fake";
  std::ofstream(bin_dir + "/wine") << "#!/bin/sh\nprintf 'ARGS=%s\\n' \"$*\"\n";
  fs::permissions(bin_dir + "/wine", fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write);

  std::string prefix = test_dir + "/Win32 Prefix";
  fs::create_directories(prefix);
  std::ofstream(prefix + "/user.reg") << "WINE REGISTRY Version 2\n#arch=win32\n";

  std::string message;
  try
  {
    Helper::run_program_under_wine(false, prefix, 1, "start /unix \"game.exe\"", "", {}, false, true, bin_dir);
  }
  catch (const std::runtime_error& error)
  {
    message = error.what();
  }
  EXPECT_TRUE(message.contains("supports only 64-bit"));
  EXPECT_TRUE(message.contains("regular Wine runner"));
  EXPECT_FALSE(fs::exists(Helper::get_umu_executable_location()));
}

TEST_F(HelperTest, BuildDesktopExecLineRejectsWin32GEProtonBottle)
{
  std::string runner_dir = test_dir + "/GE-Proton11-3";
  std::string bin_dir = runner_dir + "/files/bin";
  fs::create_directories(bin_dir);
  std::ofstream(bin_dir + "/wine") << "fake";
  std::ofstream(runner_dir + "/proton") << "fake";
  std::ofstream(runner_dir + "/toolmanifest.vdf") << "fake";
  std::string prefix = test_dir + "/Win32 Prefix";
  fs::create_directories(prefix);
  std::ofstream(prefix + "/user.reg") << "WINE REGISTRY Version 2\n#arch=win32\n";

  EXPECT_THROW(Helper::build_desktop_exec_line(false, prefix, bin_dir, "/games/game.exe"), std::runtime_error);
}

TEST_F(HelperTest, MissingManagedComponentProducesUserFacingError)
{
  fs::remove(Helper::get_umu_executable_location());

  std::string message;
  try
  {
    Helper::require_umu_available();
  }
  catch (const std::runtime_error& error)
  {
    message = error.what();
  }
  EXPECT_TRUE(message.contains("could not prepare GE-Proton support"));
  EXPECT_TRUE(message.contains("internet connection"));
  EXPECT_TRUE(message.contains("try again"));
  EXPECT_FALSE(message.contains("umu"));
  EXPECT_FALSE(message.contains("PATH"));
  EXPECT_FALSE(message.contains("Install"));
}

// Test create_desktop_file function

TEST_F(HelperTest, CreateDesktopFileWritesEntry)
{
  std::string target_dir = test_dir + "/applications";
  bool success = Helper::create_desktop_file(target_dir, "winegui-test-app.desktop", "Test App", "A test comment",
                                             "env WINEPREFIX=\"/home/user/.wine\" wine64 start \"notepad\"", "logo_big.png", "TestBottle", false,
                                             "/home/user/.wine", "notepad");
  EXPECT_TRUE(success);

  std::string file_path = target_dir + "/winegui-test-app.desktop";
  EXPECT_TRUE(fs::exists(file_path));

  std::ifstream file(file_path);
  std::string contents((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  EXPECT_TRUE(contents.find("[Desktop Entry]") != std::string::npos);
  EXPECT_TRUE(contents.find("Type=Application") != std::string::npos);
  EXPECT_TRUE(contents.find("Name=Test App") != std::string::npos);
  EXPECT_TRUE(contents.find("Comment=A test comment") != std::string::npos);
  EXPECT_TRUE(contents.find("Exec=env WINEPREFIX=\"/home/user/.wine\" wine64 start \"notepad\"") != std::string::npos);
  EXPECT_TRUE(contents.find("X-WineGUI-Bottle=TestBottle") != std::string::npos);
  EXPECT_TRUE(contents.find("X-WineGUI-Managed=true") != std::string::npos);
  EXPECT_TRUE(contents.find("X-WineGUI-BottlePath=/home/user/.wine") != std::string::npos);
  EXPECT_TRUE(contents.find("X-WineGUI-ApplicationCommand=bm90ZXBhZA==") != std::string::npos);
}

TEST_F(HelperTest, CopyAndRenameRequireAnUnusedDestination)
{
  const std::string source = test_dir + "/Source";
  const std::string target = test_dir + "/Other";
  fs::create_directories(source);
  fs::create_directory(target);
  std::ofstream(target + "/winegui.ini") << "keep me";
  std::ofstream(source + "/winegui.ini") << "original";
  fs::create_directory_symlink(target, test_dir + "/link");
  for (const auto& destination : {target, test_dir + "/link", source})
  {
    EXPECT_THROW(Helper::copy_wine_bottle_folder(source, destination), std::runtime_error);
    EXPECT_THROW(Helper::rename_wine_bottle_folder(source, destination), std::runtime_error);
  }
  EXPECT_EQ(Glib::file_get_contents(target + "/winegui.ini"), "keep me");
  EXPECT_EQ(Glib::file_get_contents(source + "/winegui.ini"), "original");
  EXPECT_FALSE(fs::exists(target + "/Source"));
}

TEST_F(HelperTest, CloneRejectsNestedStorageBeforeCopying)
{
  const auto source = test_dir + "/Source";
  const auto storage = source + "/subdir";
  fs::create_directories(storage);
  fs::create_directory_symlink(storage, test_dir + "/alias");
  for (const auto& target : {source + "/copy", storage + "/copy", test_dir + "/alias/copy"})
  {
    SCOPED_TRACE(target);
    try
    {
      Helper::copy_wine_bottle_folder(source, target);
      FAIL() << "Nested clone was accepted";
    }
    catch (const std::runtime_error& error)
    {
      EXPECT_NE(std::string(error.what()).find("outside the original"), std::string::npos);
    }
    EXPECT_FALSE(fs::exists(target));
  }
  Helper::copy_wine_bottle_folder(source, source + "-copy");
  EXPECT_TRUE(fs::is_directory(source + "-copy/subdir"));
}

TEST_F(HelperTest, FailedCloneConfigurationLeavesNoDuplicateMachineId)
{
  const auto source = test_dir + "/Source";
  const auto clone = test_dir + "/Copy";
  fs::create_directory(source);
  const auto original = BottleConfigFile::get_default_config(source);
  ASSERT_TRUE(BottleConfigFile::write_config_file(source, original, {}));
  auto fail_save = [&]
  {
    EXPECT_TRUE(fs::exists(clone + "/winegui.ini"));
    throw std::runtime_error("Could not save clone configuration");
  };
  EXPECT_THROW(Helper::copy_wine_bottle_folder(source, clone, fail_save), std::runtime_error);
  EXPECT_FALSE(fs::exists(clone));
  EXPECT_EQ(std::get<0>(BottleConfigFile::read_config_file(source)).library.machine_id, original.library.machine_id);
  Helper::copy_wine_bottle_folder(source, clone);
  EXPECT_TRUE(fs::exists(clone + "/winegui.ini"));
}

TEST_F(HelperTest, FailedMachineSetupCanRetryWithoutFollowingDriveLinks)
{
  const auto target = test_dir + "/Retry";
  const auto bin = test_dir + "/system/bin";
  const auto outside = test_dir + "/outside";
  fs::create_directory(outside);
  std::ofstream(outside + "/keep") << "data";
  auto fail_setup = [&]
  {
    fs::create_directory_symlink(outside, target + "/drive");
    Helper::set_virtual_desktop(target, "invalid", false, bin);
  };
  EXPECT_THROW(Helper::initialize_machine_folder(target, fail_setup, bin), std::runtime_error);
  EXPECT_FALSE(fs::exists(target));
  EXPECT_EQ(Glib::file_get_contents(outside + "/keep"), "data");

  Helper::initialize_machine_folder(target, [&] { std::ofstream(target + "/keep") << "retry"; }, bin);
  EXPECT_THROW(Helper::initialize_machine_folder(target, fail_setup, bin), std::runtime_error);
  EXPECT_EQ(Glib::file_get_contents(target + "/keep"), "retry");
}

TEST_F(HelperTest, FailedSetupDoesNotDeleteAReplacementDirectory)
{
  const auto target = test_dir + "/Replaced";
  auto replace = [&]
  {
    fs::remove(target);
    fs::create_directory(target);
    std::ofstream(target + "/keep") << "replacement";
    throw std::runtime_error("Interrupted");
  };
  EXPECT_THROW(Helper::initialize_machine_folder(target, replace), std::runtime_error);
  EXPECT_EQ(Glib::file_get_contents(target + "/keep"), "replacement");
}

TEST_F(HelperTest, ClonePreservesDriveLinksAndRejectsRepeat)
{
  const std::string source = test_dir + "/My machine";
  const std::string clone = source + "_copy";
  fs::create_directories(source + "/dosdevices");
  fs::create_directory(source + "/drive_c");
  fs::create_directory_symlink("../drive_c", source + "/dosdevices/c:");
  fs::create_symlink("/missing-device", source + "/dosdevices/d:");
  std::ofstream(source + "/drive_c/test.txt") << "data";
  Helper::copy_wine_bottle_folder(source, clone);
  EXPECT_EQ(fs::read_symlink(clone + "/dosdevices/c:"), "../drive_c");
  EXPECT_EQ(fs::read_symlink(clone + "/dosdevices/d:"), "/missing-device");
  EXPECT_EQ(Glib::file_get_contents(clone + "/drive_c/test.txt"), "data");
  EXPECT_THROW(Helper::copy_wine_bottle_folder(source, clone), std::runtime_error);
}

TEST_F(HelperTest, BuiltinShortcutDoesNotAdoptMatchingCustomId)
{
  const auto dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  const std::string file = "winegui-example-notepad.desktop";
  const std::string prefix = test_dir + "/example";
  ASSERT_TRUE(Helper::create_desktop_file(dir, file, "Notepad", "Text editor", "old-exec", "", "Example", false, prefix, "notepad"));
  BottleConfigData config;
  config.name = "Example";
  std::map<int, ApplicationData> apps{{0, {"Notepad", "Custom", "notepad", "other"}}};
  EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, prefix, config, apps, prefix).empty());
  apps.at(0).command = "winefile";
  EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, prefix, config, apps, prefix).empty());
  auto entry = Glib::KeyFile::create();
  ASSERT_TRUE(entry->load_from_file(dir + "/" + file));
  EXPECT_TRUE(entry->get_string("Desktop Entry", "X-WineGUI-ApplicationId").empty());
  EXPECT_EQ(entry->get_string("Desktop Entry", "Comment"), "Text editor");
  EXPECT_EQ(entry->get_string("Desktop Entry", "Exec").raw(), Helper::build_desktop_exec_line(false, prefix, "", "notepad"));
  fs::remove(dir + "/" + file);
}

TEST_F(HelperTest, RenamedApplicationKeepsNewPathAfterRefresh)
{
  const auto dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  const std::string file = "winegui-moved-editor.desktop";
  const std::string source = test_dir + "/Old";
  const std::string target = test_dir + "/Moved";
  fs::create_directory(source);
  BottleConfigData config;
  config.name = "Moved";
  std::map<int, ApplicationData> apps{{0, {"Editor", "", source + "/edit.exe", "id"}}, {1, {"Other", "", source + "2/app.exe", "other"}}};
  ASSERT_TRUE(Helper::create_desktop_file(dir, file, "Editor", "", "old-exec", "", config.name, false, source, apps.at(0).command, "id"));
  Helper::rename_wine_bottle_folder(source, target);
  EXPECT_TRUE(Helper::rebase_application_commands(apps, source, target));
  EXPECT_EQ(apps.at(1).command, source + "2/app.exe");
  ASSERT_TRUE(BottleConfigFile::write_config_file(target, config, apps));
  EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, source, config, apps, target).empty());
  const auto reloaded = std::get<1>(BottleConfigFile::read_config_file(target));
  EXPECT_EQ(reloaded.at(0).command, target + "/edit.exe");
  EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, target, config, reloaded, target).empty());
  auto entry = Glib::KeyFile::create();
  ASSERT_TRUE(entry->load_from_file(dir + "/" + file));
  EXPECT_EQ(entry->get_string("Desktop Entry", "Exec").raw(), Helper::build_desktop_exec_line(false, target, "", target + "/edit.exe"));
  fs::remove(dir + "/" + file);
}

TEST_F(HelperTest, WinetricksRepairDefersOnlyUntilTheScriptIsInstalled)
{
  const auto dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  const std::string file = "winegui-tools-winetricks.desktop";
  const std::string prefix = test_dir + "/tools";
  const std::string command = "winetricks --gui -q";
  ASSERT_TRUE(Helper::create_desktop_file(dir, file, "Winetricks", "", "old-exec", "", "Tools", false, prefix, command));
  BottleConfigData config;
  config.name = "Tools";
  const auto script = Helper::get_winetricks_location();
  fs::remove(script);
  std::set<std::string> pending;
  EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, prefix, config, {}, prefix, &pending).empty());
  EXPECT_TRUE(pending.contains(prefix));
  EXPECT_NE(Glib::file_get_contents(dir + "/" + file).find("old-exec"), std::string::npos);
  write_executable(script);
  EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, prefix, config, {}, prefix).empty());
  EXPECT_NE(Glib::file_get_contents(dir + "/" + file).find(script), std::string::npos);
  fs::remove(dir + "/" + file);
}

TEST_F(HelperTest, ManagedShortcutFollowsTheEditedApplicationId)
{
  const auto dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  const std::string prefix = test_dir + "/custom-prefix";
  const std::string file = "winegui-office-editor.desktop";
  const std::string renamed = dir + "/winegui-office-files.desktop";
  fs::remove(renamed);
  ASSERT_TRUE(Helper::create_desktop_file(dir, file, "Editor", "Old", "old-exec", "", "Office", false, prefix, "notepad", "editor-id"));

  BottleConfigData config;
  config.name = "Office";
  std::map<int, ApplicationData> apps{{0, {"Editor", "Old", "notepad", "other-id"}}, {1, {"Files", "New", "winefile", "editor-id"}}};
  EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, prefix, config, apps, prefix).empty());
  EXPECT_FALSE(fs::exists(dir + "/" + file));
  auto entry = Glib::KeyFile::create();
  ASSERT_TRUE(entry->load_from_file(renamed));
  EXPECT_EQ(entry->get_string("Desktop Entry", "X-WineGUI-ApplicationId"), "editor-id");
  EXPECT_EQ(entry->get_string("Desktop Entry", "X-WineGUI-ApplicationCommand"), "d2luZWZpbGU=");
  EXPECT_EQ(entry->get_string("Desktop Entry", "Comment"), "New");
  EXPECT_EQ(entry->get_string("Desktop Entry", "Exec").raw(), Helper::build_desktop_exec_line(false, prefix, "", "winefile"));
  fs::remove(renamed);
}

TEST_F(HelperTest, OlderManagedShortcutRequiresAnUnambiguousNameAndCommand)
{
  const auto dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  const std::string prefix = test_dir + "/legacy-managed";
  const std::string file = "winegui-work-editor.desktop";
  ASSERT_TRUE(Helper::create_desktop_file(dir, file, "Editor", "", "old-exec", "", "Work", false, prefix, "notepad"));
  BottleConfigData config;
  config.name = "Work";
  std::map<int, ApplicationData> apps{{0, {"Editor", "", "notepad", "one"}}, {1, {"Editor", "", "notepad", "two"}}};
  auto entry = Glib::KeyFile::create();
  // Simulate an export written before application IDs were recorded.
  ASSERT_TRUE(entry->load_from_file(dir + "/" + file));
  entry->remove_key("Desktop Entry", "X-WineGUI-ApplicationId");
  ASSERT_TRUE(entry->save_to_file(dir + "/" + file));
  auto refresh = [&]()
  {
    EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, prefix, config, apps, prefix).empty());
    ASSERT_TRUE(entry->load_from_file(dir + "/" + file));
  };
  refresh();
  EXPECT_FALSE(entry->has_key("Desktop Entry", "X-WineGUI-ApplicationId"));
  apps.at(0).command = "winefile";
  refresh();
  EXPECT_EQ(entry->get_string("Desktop Entry", "X-WineGUI-ApplicationId"), "two");
  fs::remove(dir + "/" + file);
}

TEST_F(HelperTest, RefreshManagedShortcutUsesCurrentBottleLaunchSettings)
{
  const std::string target_dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  const std::string old_path = test_dir + "/old-prefix";
  const std::string new_path = test_dir + "/new-prefix";
  const std::string old_file = target_dir + "/winegui-affinity-old-test-app.desktop";
  const std::string new_file = target_dir + "/winegui-affinity-new-affinity-test-app.desktop";
  fs::remove(old_file);
  fs::remove(new_file);

  ASSERT_TRUE(Helper::create_desktop_file(target_dir, "winegui-affinity-old-test-app.desktop", "Affinity Test App", "",
                                          "env WINEPREFIX='old' wine old.exe", "logo.png", "Affinity Old", false, old_path, "test.exe"));

  BottleConfigData config;
  config.name = "Affinity New";
  config.wine_bin_path = "";
  config.cpu_core_limit = 1;
  std::map<int, ApplicationData> applications{{0, {"Affinity Test App", "", "test.exe"}}};
  EXPECT_TRUE(Helper::refresh_managed_shortcuts("Affinity Old", old_path, config, applications, new_path).empty());
  EXPECT_FALSE(fs::exists(old_file));
  ASSERT_TRUE(fs::exists(new_file));

  auto keyfile = Glib::KeyFile::create();
  keyfile->load_from_file(new_file);
  EXPECT_EQ(keyfile->get_string("Desktop Entry", "X-WineGUI-Bottle"), "Affinity New");
  EXPECT_EQ(keyfile->get_string("Desktop Entry", "X-WineGUI-BottlePath").raw(), new_path);
  EXPECT_NE(keyfile->get_string("Desktop Entry", "Exec").find("taskset"), std::string::npos);
  EXPECT_NE(keyfile->get_string("Desktop Entry", "Exec").find(new_path), std::string::npos);
  fs::remove(new_file);
}

TEST_F(HelperTest, RefreshManagedShortcutMigratesCommandFromLegacyExec)
{
  const std::string target_dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  const std::string old_path = test_dir + "/legacy-prefix";
  const std::string shortcut = target_dir + "/winegui-legacy-bottle-legacy-game.desktop";
  fs::remove(shortcut);
  fs::create_directories(target_dir);
  std::ofstream(shortcut) << "[Desktop Entry]\n"
                             "Type=Application\n"
                             "Name=Legacy Game\n"
                             "Exec=env WINEPREFIX=\""
                          << old_path
                          << "\" wine start /unix \"/legacy/menu/Game Launcher.exe\"\n"
                             "X-WineGUI-Bottle=Legacy Bottle\n";

  BottleConfigData config;
  config.name = "Legacy Bottle";
  std::map<int, ApplicationData> applications;
  EXPECT_TRUE(Helper::refresh_managed_shortcuts("Legacy Bottle", old_path, config, applications, old_path).empty());

  auto keyfile = Glib::KeyFile::create();
  keyfile->load_from_file(shortcut);
  EXPECT_TRUE(keyfile->get_boolean("Desktop Entry", "X-WineGUI-Managed"));
  EXPECT_EQ(keyfile->get_string("Desktop Entry", "X-WineGUI-ApplicationCommand").raw(), "L2xlZ2FjeS9tZW51L0dhbWUgTGF1bmNoZXIuZXhl");
  EXPECT_NE(keyfile->get_string("Desktop Entry", "Exec").find("/legacy/menu/Game Launcher.exe"), std::string::npos);
  fs::remove(shortcut);
}

TEST_F(HelperTest, RefreshManagedShortcutTranslatesCommandWhenPrefixMoves)
{
  const std::string target_dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  const std::string old_path = test_dir + "/old-prefix";
  const std::string new_path = test_dir + "/renamed-prefix";
  const std::string old_file = target_dir + "/winegui-old-bottle-prefix-game.desktop";
  const std::string new_file = target_dir + "/winegui-renamed-bottle-prefix-game.desktop";
  const std::string old_command = old_path + "/drive_c/Games/Prefix Game.exe";
  const std::string new_command = new_path + "/drive_c/Games/Prefix Game.exe";
  fs::remove(old_file);
  fs::remove(new_file);

  ASSERT_TRUE(Helper::create_desktop_file(target_dir, "winegui-old-bottle-prefix-game.desktop", "Prefix Game", "",
                                          "env WINEPREFIX='old' wine start /unix 'old'", "logo.png", "Old Bottle", false, old_path, old_command));

  BottleConfigData config;
  config.name = "Renamed Bottle";
  std::map<int, ApplicationData> applications;
  EXPECT_TRUE(Helper::refresh_managed_shortcuts("Old Bottle", old_path, config, applications, new_path).empty());
  EXPECT_FALSE(fs::exists(old_file));
  ASSERT_TRUE(fs::exists(new_file));

  auto keyfile = Glib::KeyFile::create();
  keyfile->load_from_file(new_file);
  gsize decoded_size = 0;
  guchar* decoded = g_base64_decode(keyfile->get_string("Desktop Entry", "X-WineGUI-ApplicationCommand").c_str(), &decoded_size);
  const std::string stored_command(reinterpret_cast<const char*>(decoded), decoded_size);
  g_free(decoded);
  EXPECT_EQ(stored_command, new_command);
  EXPECT_NE(keyfile->get_string("Desktop Entry", "Exec").find(new_command), std::string::npos);
  EXPECT_EQ(keyfile->get_string("Desktop Entry", "Exec").find(old_command), std::string::npos);
  fs::remove(new_file);
}

TEST_F(HelperTest, RefreshManagedShortcutUpdatesUnmappableLegacyExecWhenPrefixMoves)
{
  const std::string target_dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  const std::string old_path = test_dir + "/old-legacy-prefix";
  const std::string new_path = test_dir + "/renamed-legacy-prefix";
  const std::string old_file = target_dir + "/winegui-old-legacy-unknown.desktop";
  const std::string new_file = target_dir + "/winegui-renamed-legacy-unknown.desktop";
  fs::remove(old_file);
  fs::remove(new_file);
  fs::create_directories(target_dir);
  std::ofstream(old_file) << "[Desktop Entry]\n"
                             "Type=Application\n"
                             "Name=Unknown\n"
                             "Exec=env WINEPREFIX=\""
                          << old_path << "\" custom-launcher --prefix \"" << old_path << "\" --cache \"" << old_path
                          << "-backup\"\n"
                             "X-WineGUI-Bottle=Old Legacy\n";

  BottleConfigData config;
  config.name = "Renamed Legacy";
  std::map<int, ApplicationData> applications;
  EXPECT_TRUE(Helper::refresh_managed_shortcuts("Old Legacy", old_path, config, applications, new_path).empty());
  EXPECT_FALSE(fs::exists(old_file));
  ASSERT_TRUE(fs::exists(new_file));

  auto keyfile = Glib::KeyFile::create();
  keyfile->load_from_file(new_file);
  EXPECT_EQ(keyfile->get_string("Desktop Entry", "X-WineGUI-Bottle"), "Renamed Legacy");
  const std::string exec_line = keyfile->get_string("Desktop Entry", "Exec");
  EXPECT_NE(exec_line.find(new_path), std::string::npos);
  EXPECT_NE(exec_line.find(old_path + "-backup"), std::string::npos);
  EXPECT_FALSE(keyfile->has_key("Desktop Entry", "X-WineGUI-Managed"));
  fs::remove(new_file);
}

// Test to_filename_part function

TEST_F(HelperTest, ToFilenamePartLowercasesAndReplacesSpaces)
{
  EXPECT_EQ(Helper::to_filename_part("Wine Config"), "wine-config");
}

TEST_F(HelperTest, ToFilenamePartDropsSpecialCharacters)
{
  EXPECT_EQ(Helper::to_filename_part("My App (2.0)!"), "my-app-20");
}

TEST_F(HelperTest, ToFilenamePartKeepsDashAndUnderscore)
{
  EXPECT_EQ(Helper::to_filename_part("office_2019-pro"), "office_2019-pro");
}

TEST_F(HelperTest, ToFilenamePartEmptyFallback)
{
  EXPECT_EQ(Helper::to_filename_part("***"), "shortcut");
}

TEST_F(HelperTest, BottleConfigurationAlwaysUsesSelectedWineAndServer)
{
  const std::string bin = test_dir + "/runner's files/bin";
  const std::string prefix = test_dir + "/new bottle";
  fs::create_directories(prefix);
  make_runner(bin);
  write_executable(
      bin + "/wine",
      "#!/bin/sh\nprintf '%s|%s|%s|%s\\n' \"$WINE\" \"$WINESERVER\" \"$WINELOADER\" \"$*\" >> \"$WINEPREFIX/trace\"\n\"$WINESERVER\" --probe\n");
  write_executable(bin + "/wineserver", "#!/bin/sh\necho selected-server >> \"$WINEPREFIX/trace\"\n");
  write_executable(test_dir + "/system/bin/wine", "#!/bin/sh\nexit 91\n");
  write_executable(test_dir + "/system/bin/wineserver", "#!/bin/sh\nexit 92\n");
  write_executable(Helper::get_winetricks_location(), "#!/bin/sh\nexec \"$WINE\" \"$@\"\n");

  Helper::create_wine_bottle(false, prefix, BottleTypes::Bit::win32, true, bin);
  Helper::set_windows_version(prefix, BottleTypes::Windows::Windows95, false, bin);
  Helper::set_virtual_desktop(prefix, "1024x768", false, bin);
  Helper::disable_virtual_desktop(prefix, false, bin);
  Helper::set_audio_driver(prefix, BottleTypes::AudioDriver::pulseaudio, false, bin);
  const std::string trace = Glib::file_get_contents(prefix + "/trace");
  std::string expected;
  for (const std::string verb : {"wineboot", "win95", "vd=1024x768", "vd=off", "sound=pulse"})
    expected += bin + "/wine|" + bin + "/wineserver|" + bin + "/wine|" + verb + "\nselected-server\n";
  EXPECT_EQ(trace, expected);
}

TEST_F(HelperTest, RunnerEnvironmentOverridesConflictingOperationVariables)
{
  const std::string bin = test_dir + "/selected/bin";
  make_runner(bin);
  const std::string prefix = test_dir + "/prefix";
  fs::create_directories(prefix);
  write_executable(bin + "/wine", "#!/bin/sh\nprintf '%s\\n' \"$WINE\" \"$WINESERVER\" \"$WINELOADER\" \"$KEEP_ME\"\n");
  const auto output = Helper::run_program_under_wine(
      false, prefix, 1, "cmd.exe", "",
      {{"WINE", "/wrong/wine"}, {"WINESERVER", "/wrong/server"}, {"WINELOADER", "/wrong/loader"}, {"KEEP_ME", "value's $literal"}}, true, true, bin);
  EXPECT_EQ(output, bin + "/wine\n" + bin + "/wineserver\n" + bin + "/wine\nvalue's $literal\n");
}

TEST_F(HelperTest, MissingSelectedExecutablesNeverFallBackToSystemWine)
{
  const std::string bin = test_dir + "/broken/bin";
  make_runner(bin);
  fs::remove(bin + "/wineserver");
  EXPECT_THROW(Helper::build_runner_command(false, bin, "wineboot"), std::runtime_error);
  EXPECT_THROW(Helper::build_winetricks_command(bin, "win95"), std::runtime_error);
  EXPECT_EQ(Helper::wait_until_wineserver_is_terminated(test_dir, bin), WineServerWaitResult::LaunchFailed);
  make_runner(bin);
  fs::remove(bin + "/wine");
  EXPECT_THROW(Helper::build_runner_command(false, bin, "wineboot"), std::runtime_error);
  make_runner(bin);
  fs::permissions(bin + "/wine", fs::perms::owner_read);
  EXPECT_THROW(Helper::build_runner_command(false, bin, "wineboot"), std::runtime_error);
}

TEST_F(HelperTest, SystemWineserverWaitSearchesPath)
{
  write_executable(test_dir + "/system/bin/wineserver", "#!/bin/sh\necho waited > \"$WINEPREFIX/waited\"\n");
  EXPECT_EQ(Helper::wait_until_wineserver_is_terminated(test_dir), WineServerWaitResult::Exited);
  EXPECT_EQ(Glib::file_get_contents(test_dir + "/waited"), "waited\n");
  write_executable(test_dir + "/system/bin/wineserver", "#!/bin/sh\nexit 9\n");
  EXPECT_EQ(Helper::wait_until_wineserver_is_terminated(test_dir), WineServerWaitResult::LaunchFailed);
}

TEST_F(HelperTest, WinetricksHonorsWine64PreferenceAndFallback)
{
  const std::string bin = test_dir + "/runner/bin";
  make_runner(bin);
  write_executable(bin + "/wine", "#!/bin/sh\necho wine\n");
  write_executable(bin + "/wine64", "#!/bin/sh\necho wine64\n");
  write_executable(Helper::get_winetricks_location(), "#!/bin/sh\nexec \"$WINE\" \"$@\"\n");
  EXPECT_EQ(Helper::run_program_under_wine(true, test_dir, 1, "winetricks --gui -q", "", {}, true, true, bin), "wine64\n");
  fs::remove(bin + "/wine64");
  EXPECT_EQ(Helper::run_program_under_wine(true, test_dir, 1, "winetricks --gui -q", "", {}, true, true, bin), "wine\n");
}

TEST_F(HelperTest, AutomaticShortcutRepairIsIdempotentAndLeavesUnmanagedFilesAlone)
{
  const std::string target = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  const std::string filename = "winegui-repair-test-repair.desktop";
  const std::string bin = test_dir + "/selected/bin";
  make_runner(bin);
  const std::string command = Helper::get_winetricks_location() + " --gui -q";
  ASSERT_TRUE(
      Helper::create_desktop_file(target, filename, "Repair", "keep comment", "old-command", "keep-icon", "Repair Test", false, test_dir, command));
  const std::string unmanaged = target + "/winegui-repair-test-unmanaged.desktop";
  std::ofstream(unmanaged) << "[Desktop Entry]\nType=Application\nName=Unmanaged\nX-WineGUI-Bottle=Repair Test\nExec=leave-me\n";
  const auto original_unmanaged = Glib::file_get_contents(unmanaged);
  BottleConfigData config;
  config.name = "Repair Test";
  config.wine_bin_path = bin;
  EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, test_dir, config, {}, test_dir).empty());
  auto keyfile = Glib::KeyFile::create();
  keyfile->load_from_file(target + "/" + filename);
  const auto args = desktop_arguments(keyfile->get_string("Desktop Entry", "Exec"));
  EXPECT_NE(std::find(args.begin(), args.end(), "WINE=" + bin + "/wine"), args.end());
  EXPECT_NE(std::find(args.begin(), args.end(), "WINESERVER=" + bin + "/wineserver"), args.end());
  EXPECT_EQ(keyfile->get_string("Desktop Entry", "Comment"), "keep comment");
  EXPECT_EQ(keyfile->get_string("Desktop Entry", "Icon"), "keep-icon");
  const auto timestamp = fs::last_write_time(target + "/" + filename);
  EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, test_dir, config, {}, test_dir).empty());
  EXPECT_EQ(timestamp, fs::last_write_time(target + "/" + filename));
  EXPECT_EQ(Glib::file_get_contents(unmanaged), original_unmanaged);
  fs::remove(target + "/" + filename);
  fs::remove(unmanaged);
}

TEST_F(HelperTest, DesktopEntryActuallyLaunchesSelectedWineWithLiteralArguments)
{
  const std::string bin = test_dir + "/runner's files/bin";
  make_runner(bin);
  write_executable(bin + "/wine", "#!/bin/sh\nprintf '%s\\n' \"$WINE\" \"$WINESERVER\" \"$@\" > \"$WINEPREFIX/desktop-trace\"\n");
  const std::string application = "game's $cash `literal` 100%.exe";
  const std::string line = Helper::build_desktop_exec_line(false, test_dir, bin, application, {{"WINESERVER", "/wrong/server"}});
  ASSERT_TRUE(Helper::create_desktop_file(test_dir, "launch.desktop", "Launch test", "", line, "", ""));
  GDesktopAppInfo* info = g_desktop_app_info_new_from_filename((test_dir + "/launch.desktop").c_str());
  ASSERT_NE(info, nullptr);
  GError* error = nullptr;
  EXPECT_TRUE(g_app_info_launch(G_APP_INFO(info), nullptr, nullptr, &error)) << (error ? error->message : "");
  g_clear_error(&error);
  g_object_unref(info);
  const std::string trace_path = test_dir + "/desktop-trace";
  for (int attempt = 0; attempt < 100 && !fs::exists(trace_path); ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  ASSERT_TRUE(fs::exists(trace_path));
  EXPECT_EQ(Glib::file_get_contents(trace_path), bin + "/wine\n" + bin + "/wineserver\nstart\n" + application + "\n");
}

TEST_F(HelperTest, SystemRunnerCannotBeReplacedByBottlePathOverride)
{
  const std::string system_bin = test_dir + "/system/bin";
  const std::string other_bin = test_dir + "/other/bin";
  make_runner(other_bin);
  write_executable(other_bin + "/wine", "#!/bin/sh\necho wrong-wine\nexit 91\n");
  write_executable(other_bin + "/wineserver", "#!/bin/sh\necho wrong-server\nexit 92\n");
  write_executable(system_bin + "/wine", "#!/bin/sh\nprintf '%s\\n' \"$WINE\" \"$WINELOADER\" \"$WINESERVER\"\n\"$WINESERVER\"\n");
  write_executable(system_bin + "/wineserver", "#!/bin/sh\necho selected-server\n");
  write_executable(Helper::get_winetricks_location(), "#!/bin/sh\nexec \"$WINE\" \"$@\"\n");
  for (const std::string command : {"cmd.exe", "winetricks --gui -q"})
  {
    SCOPED_TRACE(command);
    EXPECT_EQ(Helper::run_program_under_wine(false, test_dir, 1, command, "", {{"PATH", other_bin + ":/usr/bin:/bin"}}, true, true),
              system_bin + "/wine\n" + system_bin + "/wine\n" + system_bin + "/wineserver\nselected-server\n");
  }
}

TEST_F(HelperTest, BottleConfigurationPropagatesWinetricksFailures)
{
  const std::string bin = test_dir + "/selected/bin";
  make_runner(bin);
  write_executable(Helper::get_winetricks_location(), "#!/bin/sh\necho configuration-failed >&2\nexit 23\n");
  EXPECT_THROW(Helper::set_windows_version(test_dir, BottleTypes::Windows::Windows95, false, bin), std::runtime_error);
  EXPECT_THROW(Helper::set_virtual_desktop(test_dir, "1024x768", false, bin), std::runtime_error);
  EXPECT_THROW(Helper::disable_virtual_desktop(test_dir, false, bin), std::runtime_error);
  EXPECT_THROW(Helper::set_audio_driver(test_dir, BottleTypes::AudioDriver::pulseaudio, false, bin), std::runtime_error);
}

TEST_F(HelperTest, MissingWinetricksDoesNotSilentlySkipBottleConfiguration)
{
  const std::string bin = test_dir + "/selected/bin";
  make_runner(bin);
  fs::remove(Helper::get_winetricks_location());
  EXPECT_THROW(Helper::set_windows_version(test_dir, BottleTypes::Windows::Windows95, false, bin), std::runtime_error);
  EXPECT_THROW(Helper::set_virtual_desktop(test_dir, "1024x768", false, bin), std::runtime_error);
  EXPECT_THROW(Helper::disable_virtual_desktop(test_dir, false, bin), std::runtime_error);
  EXPECT_THROW(Helper::set_audio_driver(test_dir, BottleTypes::AudioDriver::pulseaudio, false, bin), std::runtime_error);
}

TEST_F(HelperTest, DetachedLaunchUsesSelectedWine64AndServerDespiteOverrides)
{
  const std::string bin = test_dir + "/selected runner's/bin";
  make_runner(bin);
  write_executable(bin + "/wine", "#!/bin/sh\necho wrong-wine > \"$WINEPREFIX/trace\"\n");
  write_executable(bin + "/wine64", "#!/bin/sh\nprintf '%s\\n' \"$WINE\" \"$WINELOADER\" \"$WINESERVER\" \"$@\" > \"$WINEPREFIX/trace.tmp\"\n"
                                    "\"$WINESERVER\" >> \"$WINEPREFIX/trace.tmp\"\nmv \"$WINEPREFIX/trace.tmp\" \"$WINEPREFIX/trace\"\n");
  write_executable(bin + "/wineserver", "#!/bin/sh\necho selected-server\n");
  Helper::launch_program_under_wine(true, test_dir, 1, "start notepad", "",
                                    {{"WINE", "/wrong/wine"}, {"WINELOADER", "/wrong/loader"}, {"WINESERVER", "/wrong/server"}}, false, false, bin);
  const std::string trace = test_dir + "/trace";
  for (int attempt = 0; attempt < 100 && !fs::exists(trace); ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  ASSERT_TRUE(fs::exists(trace));
  EXPECT_EQ(Glib::file_get_contents(trace), bin + "/wine64\n" + bin + "/wine64\n" + bin + "/wineserver\nstart\nnotepad\nselected-server\n");
}

TEST_F(HelperTest, DesktopWinetricksActuallyLaunchesSelectedWineAndServer)
{
  const std::string bin = test_dir + "/runner's $literal 100%/bin";
  make_runner(bin);
  write_executable(Helper::get_winetricks_location(), "#!/bin/sh\nexec \"$WINE\" \"$@\"\n");
  write_executable(bin + "/wine", "#!/bin/sh\nprintf '%s\\n' \"$WINE\" \"$WINELOADER\" \"$WINESERVER\" \"$@\" > \"$WINEPREFIX/trace.tmp\"\n"
                                  "\"$WINESERVER\" >> \"$WINEPREFIX/trace.tmp\"\nmv \"$WINEPREFIX/trace.tmp\" \"$WINEPREFIX/trace\"\n");
  write_executable(bin + "/wineserver", "#!/bin/sh\necho selected-server\n");
  const auto line = Helper::build_desktop_exec_line(false, test_dir, bin, Helper::get_winetricks_location() + " --gui -q",
                                                    {{"WINE", "/wrong/wine"}, {"WINESERVER", "/wrong/server"}});
  ASSERT_TRUE(Helper::create_desktop_file(test_dir, "winetricks.desktop", "Winetricks test", "", line, "", ""));
  GDesktopAppInfo* info = g_desktop_app_info_new_from_filename((test_dir + "/winetricks.desktop").c_str());
  ASSERT_NE(info, nullptr);
  GError* error = nullptr;
  EXPECT_TRUE(g_app_info_launch(G_APP_INFO(info), nullptr, nullptr, &error)) << (error ? error->message : "");
  g_clear_error(&error);
  g_object_unref(info);
  const std::string trace = test_dir + "/trace";
  for (int attempt = 0; attempt < 100 && !fs::exists(trace); ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  ASSERT_TRUE(fs::exists(trace));
  EXPECT_EQ(Glib::file_get_contents(trace), bin + "/wine\n" + bin + "/wine\n" + bin + "/wineserver\n--gui\n-q\nselected-server\n");
}

TEST_F(HelperTest, BottleCreationPassesRequestedArchitectureToSelectedRunner)
{
  const std::string bin = test_dir + "/selected/bin";
  make_runner(bin);
  write_executable(bin + "/wine",
                   "#!/bin/sh\nprintf '%s\\n' \"$WINEARCH\" \"$WINEDLLOVERRIDES\" \"$WINE\" \"$WINESERVER\" \"$@\" > \"$WINEPREFIX/trace\"\n");
  for (const auto bit : {BottleTypes::Bit::win32, BottleTypes::Bit::win64})
  {
    const std::string arch = bit == BottleTypes::Bit::win32 ? "win32" : "win64";
    SCOPED_TRACE(arch);
    Helper::create_wine_bottle(false, test_dir, bit, true, bin);
    EXPECT_EQ(Glib::file_get_contents(test_dir + "/trace"), arch + "\nmscoree=d;mshtml=d\n" + bin + "/wine\n" + bin + "/wineserver\nwineboot\n");
  }
}

TEST_F(HelperTest, NonExecutableSelectedServerPreventsAllLaunchPaths)
{
  const std::string bin = test_dir + "/broken/bin";
  make_runner(bin);
  write_executable(bin + "/wine", "#!/bin/sh\necho unexpected-launch > \"$WINEPREFIX/trace\"\n");
  fs::permissions(bin + "/wineserver", fs::perms::owner_read);
  EXPECT_THROW(Helper::create_wine_bottle(false, test_dir, BottleTypes::Bit::win32, true, bin), std::runtime_error);
  EXPECT_THROW(Helper::set_windows_version(test_dir, BottleTypes::Windows::Windows95, false, bin), std::runtime_error);
  EXPECT_THROW(Helper::run_program_under_wine(false, test_dir, 1, "notepad", "", {}, true, true, bin), std::runtime_error);
  EXPECT_THROW(Helper::launch_program_under_wine(false, test_dir, 1, "notepad", "", {}, false, false, bin), std::runtime_error);
  EXPECT_THROW(Helper::build_desktop_exec_line(false, test_dir, bin, "notepad"), std::runtime_error);
  EXPECT_EQ(Helper::wait_until_wineserver_is_terminated(test_dir, bin), WineServerWaitResult::LaunchFailed);
  EXPECT_FALSE(fs::exists(test_dir + "/trace"));
}

static MachineIdentity create_test_machine(const fs::path& path)
{
  fs::create_directories(path / "drive_c/windows");
  std::ofstream(path / "system.reg") << "WINE REGISTRY Version 2\n#arch=win64\n";
  std::ofstream(path / "user.reg") << "WINE REGISTRY Version 2\n#arch=win64\n";
  auto [config, apps] = BottleConfigFile::read_config_file(path.string());
  return {config.library.machine_id, path.string()};
}

TEST_F(HelperTest, MachineIconBoundsStoredPngBeforeDecoding)
{
  const auto file = MachineIcon::path(test_dir);
  // Only the PNG signature and IHDR are needed for the preflight check.
  std::string header("\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\1\0\0\0\1\0", 24);
  header.resize(33);
  Glib::file_set_contents(file.string(), header);
  ASSERT_TRUE(MachineIcon::load(test_dir));
  for (const int offset : {19, 23})
  {
    auto oversized = header;
    oversized[offset] = 1; // 257 pixels
    Glib::file_set_contents(file.string(), oversized);
    EXPECT_FALSE(MachineIcon::load(test_dir));
  }
  Glib::file_set_contents(file.string(), header);
  fs::resize_file(file, MachineIcon::max_bytes + 1);
  EXPECT_FALSE(MachineIcon::load(test_dir));
  Glib::file_set_contents(file.string(), std::string(50, 'x'));
  EXPECT_FALSE(MachineIcon::load(test_dir));
}

TEST_F(HelperTest, FailedIconSaveStillMigratesRenamedMachineShortcut)
{
  const auto dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  const std::string file = "winegui-icon-failure-editor.desktop";
  const auto machine = create_test_machine(fs::path(test_dir) / "Old");
  const auto target = test_dir + "/New";
  auto config = BottleConfigFile::get_default_config(machine.prefix);
  config.name = "Icon Failure";
  config.library.machine_id = machine.machine_id;
  std::map<int, ApplicationData> apps{{0, {"Editor", "", machine.prefix + "/edit.exe", "id"}}};
  ASSERT_TRUE(Helper::create_desktop_file(dir, file, "Editor", "", "old-exec", "", config.name, false, machine.prefix, apps.at(0).command, "id"));
  fs::create_symlink("other", MachineIcon::path(machine.prefix));
  Helper::rename_wine_bottle_folder(machine.prefix, target);
  ASSERT_TRUE(Helper::rebase_application_commands(apps, machine.prefix, target));
  ASSERT_TRUE(BottleConfigFile::write_config_file(target, config, apps));
  ASSERT_TRUE(BottleConfigFile::matches_machine({machine.machine_id, target}));
  EXPECT_THROW(Helper::finish_machine_edit(config.name, machine.prefix, config, apps, target, "icon"), std::runtime_error);
  auto entry = Glib::KeyFile::create();
  ASSERT_TRUE(entry->load_from_file(dir + "/" + file));
  EXPECT_EQ(entry->get_string("Desktop Entry", "Exec").raw(), Helper::build_desktop_exec_line(false, target, "", target + "/edit.exe"));
  fs::remove(dir + "/" + file);
}

TEST_F(HelperTest, MachineIconSurvivesCloningAndResetsIndependently)
{
  const auto source = create_test_machine(fs::path(test_dir) / "Original");
  const auto file = MachineIcon::path(source.prefix);
  MachineIcon::save(source, std::nullopt);
  EXPECT_FALSE(fs::exists(file));
  const std::string bytes("a\0b", 3);
  MachineIcon::save(source, bytes);
  MachineIcon::save(source, std::nullopt);
  const MachineIdentity copy{source.machine_id, test_dir + "/Copy"};
  Helper::copy_wine_bottle_folder(source.prefix, copy.prefix);
  EXPECT_EQ(Glib::file_get_contents(MachineIcon::path(copy.prefix).string()), bytes);
  MachineIcon::save(copy, std::string{});
  EXPECT_FALSE(fs::exists(MachineIcon::path(copy.prefix)));
  EXPECT_EQ(Glib::file_get_contents(file.string()), bytes);
}

TEST_F(HelperTest, MachineIconRejectsChangedTargetsAndLinks)
{
  const auto machine = create_test_machine(fs::path(test_dir) / "Test");
  const MachineIdentity stale{BottleConfigFile::new_id(), machine.prefix};
  EXPECT_THROW(MachineIcon::save(stale, "new icon"), std::runtime_error);
  const auto other = test_dir + "/other";
  std::ofstream(other) << "original";
  fs::create_symlink(other, MachineIcon::path(machine.prefix));
  EXPECT_THROW(MachineIcon::save(machine, "new icon"), std::runtime_error);
  EXPECT_EQ(Glib::file_get_contents(other), "original");
}

TEST_F(HelperTest, CustomMachineSurvivesDisconnectAndIgnoresUnrelatedPrefixes)
{
  const auto root = fs::path(test_dir);
  const auto drive = root / "External drive";
  const auto record = root / "records";
  const auto machine = create_test_machine(drive / "Game");
  create_test_machine(drive / "Other");
  CustomMachines(record).save(machine);
  fs::rename(drive, root / "offline");
  std::vector<std::string> paths;
  CustomMachines(record).append_available(paths);
  EXPECT_TRUE(paths.empty());
  EXPECT_FALSE(fs::exists(drive));
  create_test_machine(drive / "Game");
  CustomMachines(record).append_available(paths);
  EXPECT_TRUE(paths.empty());
  fs::rename(drive, root / "replacement");
  fs::rename(root / "offline", drive);
  CustomMachines(record).append_available(paths);
  EXPECT_EQ(paths, std::vector<std::string>{machine.prefix});
  CustomMachines(record).append_available(paths);
  EXPECT_EQ(paths.size(), 1u);
}

TEST_F(HelperTest, CustomMachineRenameCloneAndDeleteKeepSeparateRecords)
{
  const auto root = fs::path(test_dir);
  const CustomMachines registry(root / "records");
  const auto machine = create_test_machine(root / "Original");
  registry.save(machine);
  const MachineIdentity renamed{machine.machine_id, (root / "Renamed").string()};
  Helper::rename_wine_bottle_folder(machine.prefix, renamed.prefix);
  registry.save(renamed);
  EXPECT_FALSE(registry.contains(machine));
  EXPECT_TRUE(registry.contains(renamed));
  const auto clone = create_test_machine(root / "Clone");
  registry.save(clone);
  registry.erase(renamed);
  std::vector<std::string> paths;
  registry.append_available(paths);
  EXPECT_EQ(paths, std::vector<std::string>{clone.prefix});
}

TEST_F(HelperTest, DiscoverOnlyWinePrefixesBeforeReadingMachineConfiguration)
{
  const auto storage = fs::path(test_dir) / "storage";
  const auto real = create_test_machine(storage / "Real");
  fs::remove(storage / "Real/winegui.ini");
  const auto broken = create_test_machine(storage / "Broken");
  std::ofstream(storage / "Broken/winegui.ini") << "[invalid";
  fs::create_directory(storage / "Documents");
  fs::create_directory(storage / "OldFolder");
  std::ofstream(storage / "OldFolder/winegui.ini") << "[General]\nName=Not a prefix\n";
  fs::create_directories(storage / "Partial/drive_c/windows");
  std::ofstream(storage / "Partial/system.reg") << "incomplete";
  fs::create_directory_symlink(storage / "Documents", storage / "Link");
  EXPECT_EQ(Helper::get_bottles_paths(storage.string(), false), (std::vector<std::string>{broken.prefix, real.prefix}));
  EXPECT_FALSE(fs::exists(storage / "Documents/winegui.ini"));
  EXPECT_FALSE(fs::exists(storage / "Real/winegui.ini"));
  EXPECT_EQ(Glib::file_get_contents(broken.prefix + "/winegui.ini"), "[invalid");
}

TEST_F(HelperTest, RemovalRequiresAValidIdentityAndAnInitializedPrefix)
{
  const auto target = create_test_machine(test_dir + "/Machine");
  const auto ini = target.prefix + "/winegui.ini";
  EXPECT_THROW(Helper::prepare_machine_removal({"", target.prefix}), std::runtime_error);
  EXPECT_THROW(Helper::prepare_machine_removal({BottleConfigFile::new_id(), target.prefix}), std::runtime_error);
  auto remove = Helper::prepare_machine_removal(target);
  fs::remove(target.prefix + "/system.reg");
  EXPECT_THROW(remove(), std::runtime_error);
  EXPECT_THROW(Helper::prepare_machine_removal(target), std::runtime_error);
  EXPECT_TRUE(fs::exists(ini));
}

TEST_F(HelperTest, ConfirmationRejectsReplacedFoldersEvenWithACopiedMachineId)
{
  const auto target = create_test_machine(test_dir + "/Machine");
  auto remove = Helper::prepare_machine_removal(target);
  fs::rename(target.prefix, test_dir + "/Original");
  fs::copy(test_dir + "/Original", target.prefix, fs::copy_options::recursive);
  EXPECT_THROW(remove(), std::runtime_error);
  EXPECT_TRUE(fs::exists(target.prefix + "/winegui.ini"));
  EXPECT_TRUE(fs::exists(test_dir + "/Original/winegui.ini"));
}

TEST_F(HelperTest, PendingDeletionPinsDirectoryUntilConfirmationEnds)
{
  const auto target = create_test_machine(test_dir + "/Machine");
  const auto backup = test_dir + "/Backup";
  fs::copy(target.prefix, backup, fs::copy_options::recursive);
  auto remove = Helper::prepare_machine_removal(target);
  fs::remove_all(target.prefix);
  fs::copy(backup, target.prefix, fs::copy_options::recursive);
  std::ofstream(target.prefix + "/restored") << "keep me";
  EXPECT_THROW(remove(), std::runtime_error);
  EXPECT_EQ(Glib::file_get_contents(target.prefix + "/restored"), "keep me");
}

TEST_F(HelperTest, ExportDistinguishesSanitisedNameCollisionsAndPreservesBothOnRefresh)
{
  const auto dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  const std::string file = "winegui-office-editor.desktop";
  const auto prefix = test_dir + "/Office";
  BottleConfigData config;
  config.name = "Office";
  std::map<int, ApplicationData> apps{{0, {"Editor", "", "notepad", "one"}}, {1, {"Editor!", "", "regedit", "two"}}};
  for (int pass = 0; pass < 2; ++pass)
  {
    for (const auto& [_, app] : apps)
      ASSERT_TRUE(Helper::create_desktop_file(dir, file, app.name, "", "initial", "", config.name, false, prefix, app.command, app.id));
  }
  EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, prefix, config, apps, prefix).empty());
  auto entry = Glib::KeyFile::create();
  for (const auto& [index, app] : apps)
  {
    const auto path = dir + "/" + (index == 0 ? file : "winegui-office-editor-2.desktop");
    ASSERT_TRUE(entry->load_from_file(path));
    EXPECT_EQ(entry->get_string("Desktop Entry", "X-WineGUI-ApplicationId"), app.id);
    EXPECT_EQ(entry->get_string("Desktop Entry", "Exec").raw(), Helper::build_desktop_exec_line(false, prefix, "", app.command));
    fs::remove(path);
  }
  EXPECT_FALSE(fs::exists(dir + "/winegui-office-editor-3.desktop"));
}

TEST_F(HelperTest, ConfirmationRejectsChangedOrUnreadableConfiguration)
{
  const auto target = create_test_machine(test_dir + "/Machine");
  auto remove = Helper::prepare_machine_removal(target);
  ASSERT_TRUE(BottleConfigFile::write_config_file(target.prefix, BottleConfigFile::get_default_config(target.prefix), {}));
  EXPECT_THROW(remove(), std::runtime_error);
  std::ofstream(target.prefix + "/winegui.ini") << "[invalid";
  EXPECT_THROW(remove(), std::runtime_error);
  EXPECT_THROW(Helper::prepare_machine_removal(target), std::runtime_error);
  EXPECT_EQ(Glib::file_get_contents(target.prefix + "/winegui.ini"), "[invalid");
}

TEST_F(HelperTest, RemoveMachineUsesLiteralFolderNameAndPreservesDriveTargets)
{
  const auto sibling = fs::path(test_dir) / "Budget 026";
  const auto selected = fs::path(test_dir) / "Budget $2026";
  fs::create_directories(sibling);
  std::ofstream(sibling / "keep.txt") << "untouched";
  fs::create_directories(selected / "dosdevices");
  fs::create_directory_symlink(sibling, selected / "dosdevices" / "z:");
  Helper::prepare_machine_removal(create_test_machine(selected))();
  EXPECT_FALSE(fs::exists(selected));
  EXPECT_EQ(Glib::file_get_contents((sibling / "keep.txt").string()), "untouched");

  const auto quoted = fs::path(test_dir) / "Bill's \"work\" folder";
  fs::create_directory(quoted);
  Helper::prepare_machine_removal(create_test_machine(quoted))();
  EXPECT_FALSE(fs::exists(quoted));
}

TEST_F(HelperTest, RemoveMachineRejectsUnsafePathsAndLeavesFilesAlone)
{
  const auto marker = test_dir + "/keep.txt";
  std::ofstream(marker) << "untouched";
  EXPECT_THROW(Helper::prepare_machine_removal({BottleConfigFile::new_id(), test_dir + "/missing"}), std::runtime_error);
  EXPECT_THROW(Helper::prepare_machine_removal({BottleConfigFile::new_id(), test_dir + "/."}), std::runtime_error);
  EXPECT_THROW(Helper::prepare_machine_removal({BottleConfigFile::new_id(), marker}), std::runtime_error);
  EXPECT_EQ(Glib::file_get_contents(marker), "untouched");
}

TEST_F(HelperTest, LegacyShortcutRequiresExactPrefixAndLinksByNameAndCommand)
{
  const auto dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  fs::create_directories(dir);
  const auto file = dir + "/winegui-office-editor.desktop";
  const auto prefix = test_dir + "/Office Files";
  BottleConfigData config;
  config.name = "Office";
  std::map<int, ApplicationData> apps{{0, {"Editor", "", "notepad", "one"}}, {1, {"Editor", "", "regedit", "two"}}};
  const std::string header = "[Desktop Entry]\nType=Application\nName=Editor\nX-WineGUI-Bottle=Office\n";
  const std::string exec = "Exec=env WINEPREFIX=\"" + prefix + "\" wine start \"notepad\"\n";
  for (const auto& other : {header + "Exec=env WINEPREFIX=\"" + prefix + "-backup\" wine start \"notepad\"\n",
                            header + "Exec=wine start \"notepad\"\n", header + "X-WineGUI-Managed=false\n" + exec})
  {
    std::ofstream(file) << other;
    EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, prefix, config, apps, prefix + "-moved").empty());
    EXPECT_EQ(Glib::file_get_contents(file), other);
  }
  std::ofstream(file) << header << exec;
  ASSERT_TRUE(Helper::refresh_managed_shortcuts(config.name, prefix, config, apps, prefix).empty());
  auto entry = Glib::KeyFile::create();
  ASSERT_TRUE(entry->load_from_file(file));
  EXPECT_EQ(entry->get_string("Desktop Entry", "X-WineGUI-BottlePath"), prefix);
  EXPECT_EQ(entry->get_string("Desktop Entry", "X-WineGUI-ApplicationId"), "one");
  const auto migrated = Glib::file_get_contents(file);
  EXPECT_TRUE(Helper::refresh_managed_shortcuts(config.name, prefix, config, apps, prefix).empty());
  EXPECT_EQ(Glib::file_get_contents(file), migrated);
  fs::remove(file);
}
