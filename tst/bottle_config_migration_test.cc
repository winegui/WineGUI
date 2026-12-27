#include <gtest/gtest.h>
#include <glibmm.h>
#include <filesystem>
#include <fstream>
#include "bottle_config_file.h"

namespace fs = std::filesystem;

class BottleConfigMigrationTest : public ::testing::Test {
protected:
  std::string test_dir;
  std::string config_file_path;

  void SetUp() override {
    test_dir = fs::temp_directory_path() / "winegui_test_migration";
    fs::create_directories(test_dir);
    config_file_path = test_dir + "/winegui.ini";
  }

  void TearDown() override {
    if (fs::exists(test_dir)) {
      fs::remove_all(test_dir);
    }
  }

  void CreateLegacyConfigFile() {
    std::ofstream config_file(config_file_path);
    config_file << "[General]\n";
    config_file << "Name=Test Bottle\n";
    config_file << "Description=Legacy config without version\n";
    config_file << "\n";
    config_file << "[Logging]\n";
    config_file << "Enabled=false\n";
    config_file << "DebugLevel=1\n";
    config_file << "\n";
    config_file << "[EnvironmentVariables]\n";
    config_file << "WINEPREFIX=/tmp/test\n";
    config_file << "WINEDEBUG=-all\n";
    config_file.close();
  }

  void CreateVersion2ConfigFile() {
    std::ofstream config_file(config_file_path);
    config_file << "[General]\n";
    config_file << "ConfigVersion=2\n";
    config_file << "Name=Test Bottle V2\n";
    config_file << "Description=Config with version 2\n";
    config_file << "\n";
    config_file << "[Wine]\n";
    config_file << "BinaryPath=/opt/wine/bin/wine\n";
    config_file << "\n";
    config_file << "[Logging]\n";
    config_file << "Enabled=true\n";
    config_file << "DebugLevel=2\n";
    config_file.close();
  }

  void CreateVersion3ConfigFile() {
    std::ofstream config_file(config_file_path);
    config_file << "[General]\n";
    config_file << "ConfigVersion=3\n";
    config_file << "Name=Test Bottle V3\n";
    config_file << "Description=Config with version 3\n";
    config_file << "\n";
    config_file << "[Wine]\n";
    config_file << "BinaryPath=/opt/wine/bin\n";
    config_file << "UseWine64=true\n";
    config_file << "\n";
    config_file << "[Logging]\n";
    config_file << "Enabled=false\n";
    config_file << "DebugLevel=1\n";
    config_file.close();
  }
};

TEST_F(BottleConfigMigrationTest, MigrateLegacyConfigToCurrentVersion) {
  CreateLegacyConfigFile();

  BottleConfigData config;
  std::map<int, ApplicationData> app_list;
  std::tie(config, app_list) = BottleConfigFile::read_config_file(test_dir);

  EXPECT_EQ(config.name, "Test Bottle");
  EXPECT_EQ(config.description, "Legacy config without version");
  EXPECT_EQ(config.wine_bin_path, "");
  EXPECT_FALSE(config.use_wine64);
  EXPECT_FALSE(config.logging_enabled);
  EXPECT_EQ(config.debug_log_level, 1);
  EXPECT_EQ(config.config_version, 4);
  EXPECT_EQ(config.cpu_core_limit, 0);
  EXPECT_EQ(config.env_vars.size(), 2);

  auto keyfile = Glib::KeyFile::create();
  keyfile->load_from_file(config_file_path);

  EXPECT_TRUE(keyfile->has_key("General", "ConfigVersion"));
  EXPECT_EQ(keyfile->get_integer("General", "ConfigVersion"), 4);
  EXPECT_TRUE(keyfile->has_key("Wine", "BinaryPath"));
  EXPECT_EQ(keyfile->get_string("Wine", "BinaryPath"), "");
  EXPECT_TRUE(keyfile->has_key("Wine", "UseWine64"));
  EXPECT_FALSE(keyfile->get_boolean("Wine", "UseWine64"));
  EXPECT_EQ(keyfile->get_integer("Performance", "CpuCoreLimit"), 0);
}

TEST_F(BottleConfigMigrationTest, MigrateVersion2ToCurrentVersion) {
  // A version 2 config is migrated through the Wine64 and CPU-limit additions
  CreateVersion2ConfigFile();

  BottleConfigData config;
  std::map<int, ApplicationData> app_list;
  std::tie(config, app_list) = BottleConfigFile::read_config_file(test_dir);

  EXPECT_EQ(config.name, "Test Bottle V2");
  EXPECT_EQ(config.description, "Config with version 2");
  EXPECT_EQ(config.wine_bin_path, "/opt/wine/bin/wine");
  EXPECT_FALSE(config.use_wine64);
  EXPECT_TRUE(config.logging_enabled);
  EXPECT_EQ(config.debug_log_level, 2);
  EXPECT_EQ(config.config_version, 4);
  EXPECT_EQ(config.cpu_core_limit, 0);

  auto keyfile = Glib::KeyFile::create();
  keyfile->load_from_file(config_file_path);
  EXPECT_EQ(keyfile->get_integer("General", "ConfigVersion"), 4);
  EXPECT_TRUE(keyfile->has_key("Wine", "UseWine64"));
  EXPECT_FALSE(keyfile->get_boolean("Wine", "UseWine64"));
}

TEST_F(BottleConfigMigrationTest, MigrateVersion3ToVersion4) {
  CreateVersion3ConfigFile();

  BottleConfigData config;
  std::map<int, ApplicationData> app_list;
  std::tie(config, app_list) = BottleConfigFile::read_config_file(test_dir);

  EXPECT_EQ(config.name, "Test Bottle V3");
  EXPECT_EQ(config.wine_bin_path, "/opt/wine/bin");
  EXPECT_TRUE(config.use_wine64);
  EXPECT_FALSE(config.logging_enabled);
  EXPECT_EQ(config.debug_log_level, 1);
  EXPECT_EQ(config.config_version, 4);
  EXPECT_EQ(config.cpu_core_limit, 0);
}

TEST_F(BottleConfigMigrationTest, CreateNewConfigFileWhenMissing) {
  ASSERT_FALSE(fs::exists(config_file_path));

  BottleConfigData config;
  std::map<int, ApplicationData> app_list;
  std::tie(config, app_list) = BottleConfigFile::read_config_file(test_dir);

  EXPECT_TRUE(fs::exists(config_file_path));
  EXPECT_EQ(config.config_version, 4);

  auto keyfile = Glib::KeyFile::create();
  keyfile->load_from_file(config_file_path);

  EXPECT_TRUE(keyfile->has_key("General", "ConfigVersion"));
  EXPECT_EQ(keyfile->get_integer("General", "ConfigVersion"), 4);
  EXPECT_TRUE(keyfile->has_key("Wine", "BinaryPath"));
  EXPECT_TRUE(keyfile->has_key("Wine", "UseWine64"));
  EXPECT_TRUE(keyfile->has_key("Performance", "CpuCoreLimit"));
}

TEST_F(BottleConfigMigrationTest, PreserveEnvironmentVariablesDuringMigration) {
  CreateLegacyConfigFile();

  BottleConfigData config;
  std::map<int, ApplicationData> app_list;
  std::tie(config, app_list) = BottleConfigFile::read_config_file(test_dir);

  ASSERT_EQ(config.env_vars.size(), 2);
  
  bool found_wineprefix = false;
  bool found_winedebug = false;
  
  for (const auto& [key, value] : config.env_vars) {
    if (key == "WINEPREFIX" && value == "/tmp/test") {
      found_wineprefix = true;
    }
    if (key == "WINEDEBUG" && value == "-all") {
      found_winedebug = true;
    }
  }
  
  EXPECT_TRUE(found_wineprefix);
  EXPECT_TRUE(found_winedebug);
}

TEST_F(BottleConfigMigrationTest, DefaultConfigValues) {
  BottleConfigData config = BottleConfigFile::get_default_config(test_dir);

  EXPECT_FALSE(config.name.empty());
  EXPECT_EQ(config.description, "");
  EXPECT_EQ(config.wine_bin_path, "");
  EXPECT_FALSE(config.use_wine64);
  EXPECT_EQ(config.cpu_core_limit, 0);
  EXPECT_FALSE(config.logging_enabled);
  EXPECT_EQ(config.debug_log_level, 1);
  EXPECT_EQ(config.config_version, 4);
  EXPECT_TRUE(config.env_vars.empty());
}

TEST_F(BottleConfigMigrationTest, WriteConfigIncludesVersion) {
  BottleConfigData config;
  config.name = "Test Write";
  config.description = "Test Description";
  config.wine_bin_path = "/usr/bin/wine";
  config.use_wine64 = true;
  config.cpu_core_limit = 3;
  config.logging_enabled = true;
  config.debug_log_level = 3;
  config.config_version = 4;

  std::map<int, ApplicationData> app_list;

  bool success = BottleConfigFile::write_config_file(test_dir, config, app_list);
  EXPECT_TRUE(success);

  auto keyfile = Glib::KeyFile::create();
  keyfile->load_from_file(config_file_path);

  EXPECT_EQ(keyfile->get_integer("General", "ConfigVersion"), 4);
  EXPECT_EQ(keyfile->get_string("General", "Name"), "Test Write");
  EXPECT_EQ(keyfile->get_string("Wine", "BinaryPath"), "/usr/bin/wine");
  EXPECT_TRUE(keyfile->get_boolean("Wine", "UseWine64"));
  EXPECT_EQ(keyfile->get_integer("Performance", "CpuCoreLimit"), 3);
  EXPECT_TRUE(keyfile->get_boolean("Logging", "Enabled"));
  EXPECT_EQ(keyfile->get_integer("Logging", "DebugLevel"), 3);
}

TEST_F(BottleConfigMigrationTest, ShortcutIdentitySurvivesEditingAndRenumbering)
{
  CreateVersion2ConfigFile();
  {
    std::ofstream file(config_file_path, std::ios::app);
    file << "\n[Application.0]\nName=First\nDescription=Old\nCommand=notepad\n"
         << "\n[Application.1]\nName=Second\nDescription=New\nCommand=notepad\n";
  }
  auto [config, apps] = BottleConfigFile::read_config_file(test_dir);
  ASSERT_EQ(apps.size(), 2u);
  const auto pinned = apps.at(1).id;
  EXPECT_FALSE(pinned.empty());
  EXPECT_NE(apps.at(0).id, pinned);
  EXPECT_EQ(std::get<1>(BottleConfigFile::read_config_file(test_dir)).at(1).id, pinned);

  apps.erase(0);
  apps.at(1).name = "Edited";
  apps.at(1).command = "winefile";
  ASSERT_TRUE(BottleConfigFile::write_config_file(test_dir, config, apps));
  const auto reloaded = std::get<1>(BottleConfigFile::read_config_file(test_dir));
  ASSERT_EQ(reloaded.size(), 1u);
  EXPECT_EQ(reloaded.at(0).id, pinned);
  EXPECT_EQ(reloaded.at(0).name, "Edited");
}

TEST_F(BottleConfigMigrationTest, DuplicateShortcutIdsCannotSelectBothRecords)
{
  BottleConfigData config;
  std::map<int, ApplicationData> apps{{0, {"A", "", "notepad", "same"}}, {1, {"B", "", "notepad", "same"}}};
  ASSERT_TRUE(BottleConfigFile::write_config_file(test_dir, config, apps));
  auto loaded = std::get<1>(BottleConfigFile::read_config_file(test_dir));
  ASSERT_EQ(loaded.size(), 2u);
  EXPECT_NE(loaded.at(0).id, loaded.at(1).id);
  EXPECT_EQ(std::get<1>(BottleConfigFile::read_config_file(test_dir)).at(1).id, loaded.at(1).id);
}

TEST_F(BottleConfigMigrationTest, ExistingMachineGetsStableIdWithoutLosingUnrelatedSettings)
{
  CreateVersion3ConfigFile();
  auto [config, apps] = BottleConfigFile::read_config_file(test_dir);
  ASSERT_TRUE(g_uuid_string_is_valid(config.library.machine_id.c_str()));
  EXPECT_TRUE(config.library.favourites.empty());

  auto file = Glib::KeyFile::create();
  file->load_from_file(config_file_path);
  file->remove_key("General", "MachineId");
  file->set_string("Extra", "Value", "keep me");
  ASSERT_TRUE(file->save_to_file(config_file_path));

  auto library = std::get<0>(BottleConfigFile::read_config_file(test_dir)).library;
  ASSERT_TRUE(g_uuid_string_is_valid(library.machine_id.c_str()));
  library.favourites = {"tool:regedit", "detected:example"};
  ASSERT_TRUE(BottleConfigFile::write_favourites(test_dir, library));
  file->load_from_file(config_file_path);
  EXPECT_EQ(file->get_string("Extra", "Value"), "keep me");
  EXPECT_EQ(file->get_string("General", "MachineId"), library.machine_id);
  EXPECT_EQ(std::get<0>(BottleConfigFile::read_config_file(test_dir)).library.favourites, library.favourites);
}

TEST_F(BottleConfigMigrationTest, FavouritesFollowMachineAndShortcutEdits)
{
  auto config = BottleConfigFile::get_default_config(test_dir);
  std::map<int, ApplicationData> apps{{0, {"First", "", "notepad", "a"}}, {1, {"Second", "", "winefile", "b"}}};
  config.library.favourites = {"custom:a", "custom:b", "tool:regedit", "detected:example"};
  ASSERT_TRUE(BottleConfigFile::write_config_file(test_dir, config, apps));
  const auto id = config.library.machine_id;
  std::tie(config, apps) = BottleConfigFile::read_config_file(test_dir);
  EXPECT_EQ(config.library.favourites.size(), 4u);
  config.name = "Renamed";
  apps.erase(0);
  apps.at(1).name = "Edited";
  ASSERT_TRUE(BottleConfigFile::write_config_file(test_dir, config, apps));

  const auto moved = test_dir + "/moved";
  fs::create_directory(moved);
  fs::rename(config_file_path, moved + "/winegui.ini");
  auto library = std::get<0>(BottleConfigFile::read_config_file(moved)).library;
  EXPECT_EQ(library.machine_id, id);
  EXPECT_EQ(library.favourites, (std::set<std::string>{"custom:b", "tool:regedit", "detected:example"}));
  library.favourites.clear();
  ASSERT_TRUE(BottleConfigFile::write_favourites(moved, library));
  EXPECT_TRUE(std::get<0>(BottleConfigFile::read_config_file(moved)).library.favourites.empty());
}

TEST_F(BottleConfigMigrationTest, IndependentCopyRejectsOriginalMachineUpdates)
{
  auto [source, apps] = BottleConfigFile::read_config_file(test_dir);
  source.library.favourites.insert("tool:regedit");
  ASSERT_TRUE(BottleConfigFile::write_favourites(test_dir, source.library));

  const auto copy = test_dir + "/copy";
  fs::create_directory(copy);
  fs::copy_file(config_file_path, copy + "/winegui.ini");
  auto duplicate = std::get<0>(BottleConfigFile::read_config_file(copy));
  duplicate.library.machine_id = BottleConfigFile::new_id();
  ASSERT_TRUE(BottleConfigFile::write_config_file(copy, duplicate, apps));
  EXPECT_EQ(duplicate.library.favourites, source.library.favourites);
  source.library.favourites.clear();
  EXPECT_FALSE(BottleConfigFile::write_favourites(copy, source.library));
  EXPECT_TRUE(BottleConfigFile::write_favourites(test_dir, source.library));
  EXPECT_TRUE(std::get<0>(BottleConfigFile::read_config_file(copy)).library.favourites.contains("tool:regedit"));
}

TEST_F(BottleConfigMigrationTest, InvalidMachineIdAndMalformedFavouritesDoNotDiscardShortcuts)
{
  CreateVersion3ConfigFile();
  {
    std::ofstream file(config_file_path, std::ios::app);
    file << "\n[Favourites]\nApplications=tool:bad\\q;\n"
         << "\n[Application.0]\nName=Demo\nDescription=Keep me\nCommand=notepad\nId=one\n";
  }
  auto file = Glib::KeyFile::create();
  file->load_from_file(config_file_path);
  file->set_string("General", "MachineId", "../another-machine");
  ASSERT_TRUE(file->save_to_file(config_file_path));

  auto [config, apps] = BottleConfigFile::read_config_file(test_dir);
  EXPECT_TRUE(g_uuid_string_is_valid(config.library.machine_id.c_str()));
  EXPECT_TRUE(config.library.favourites.empty());
  ASSERT_EQ(apps.size(), 1u);
  EXPECT_EQ(apps.at(0).id, "one");
  EXPECT_EQ(std::get<0>(BottleConfigFile::read_config_file(test_dir)).library.machine_id, config.library.machine_id);
}

TEST_F(BottleConfigMigrationTest, DescriptionsAreOptionalAndRefreshPreservesBothShortcuts)
{
  const std::string original = "[General]\nConfigVersion=4\nMachineId=bf7d1d0e-3229-420e-b820-c6161bcc378c\nName=Studio\n"
                               "[Wine]\nBinaryPath=/my/wine\n[Logging]\nEnabled=false\nDebugLevel=1\n"
                               "[Application.0]\nName=One\nCommand=notepad\nId=one\n"
                               "[Application.1]\nName=Two\nDescription=Second\nCommand=winefile\nId=two\n"
                               "[Favourites]\nApplications=custom:one;custom:two;\n";
  std::ofstream(config_file_path) << original;
  for (int refresh = 0; refresh < 2; ++refresh)
  {
    auto [config, apps] = BottleConfigFile::read_config_file(test_dir);
    ASSERT_TRUE(config.load_error.empty());
    EXPECT_TRUE(config.description.empty());
    ASSERT_EQ(apps.size(), 2u);
    EXPECT_TRUE(apps.at(0).description.empty());
    EXPECT_EQ(apps.at(1).description, "Second");
    EXPECT_EQ(config.library.favourites, (std::set<std::string>{"custom:one", "custom:two"}));
    EXPECT_EQ(Glib::file_get_contents(config_file_path), original);
  }
}

TEST_F(BottleConfigMigrationTest, FailedReadCannotOverwriteTheOriginalFile)
{
  const std::string partial = "[General]\nName=Studio\n[Logging]\nEnabled=true\nDebugLevel=1\n"
                              "[Application.0]\nName=One\nCommand=notepad\nId=one\n"
                              "[Application.1]\nName=Two\nId=two\n"
                              "[Favourites]\nApplications=custom:one;custom:two;\n";
  for (const std::string& original :
       {partial, std::string("[invalid\nName=Test\n"),
        std::string("[General]\nConfigVersion=broken\nName=Demo\n[Logging]\nEnabled=true\nDebugLevel=1\n"),
        std::string("[General]\nConfigVersion=99\nName=Future\n[Wine]\nBinaryPath=\n[Logging]\nEnabled=true\nDebugLevel=1\n")})
  {
    SCOPED_TRACE(original);
    std::ofstream(config_file_path) << original;
    auto [config, apps] = BottleConfigFile::read_config_file(test_dir);
    EXPECT_FALSE(config.load_error.empty());
    EXPECT_TRUE(config.library.machine_id.empty());
    EXPECT_TRUE(apps.empty());
    EXPECT_EQ(Glib::file_get_contents(config_file_path), original);
    EXPECT_FALSE(BottleConfigFile::write_config_file(test_dir, config, apps));
    EXPECT_FALSE(BottleConfigFile::write_favourites(test_dir, config.library));
    EXPECT_EQ(Glib::file_get_contents(config_file_path), original);
  }
}

TEST_F(BottleConfigMigrationTest, DanglingConfigLinkIsNotReplacedByDefaults)
{
  fs::create_symlink("missing.ini", config_file_path);
  const auto [config, apps] = BottleConfigFile::read_config_file(test_dir);
  EXPECT_FALSE(config.load_error.empty());
  EXPECT_TRUE(fs::is_symlink(config_file_path));
  EXPECT_FALSE(fs::exists(test_dir + "/missing.ini"));
}

TEST_F(BottleConfigMigrationTest, EditTargetDoesNotFollowAReplacementWithTheSameNameAndFolder)
{
  const auto [beta, apps] = BottleConfigFile::read_config_file(test_dir);
  const MachineIdentity target{beta.library.machine_id, test_dir};
  ASSERT_TRUE(BottleConfigFile::matches_machine(target));

  auto replacement = beta;
  replacement.library.machine_id = BottleConfigFile::new_id();
  ASSERT_TRUE(BottleConfigFile::write_config_file(test_dir, replacement, apps));
  const auto untouched = Glib::file_get_contents(config_file_path);
  EXPECT_FALSE(BottleConfigFile::matches_machine(target));
  EXPECT_FALSE(BottleConfigFile::matches_machine({"", test_dir}));
  EXPECT_EQ(Glib::file_get_contents(config_file_path), untouched);
}

TEST_F(BottleConfigMigrationTest, CheckingAnEditTargetCannotCreateOrRepairAMissingIdentity)
{
  const MachineIdentity target{BottleConfigFile::new_id(), test_dir};
  EXPECT_FALSE(BottleConfigFile::matches_machine(target));
  EXPECT_FALSE(fs::exists(config_file_path));

  CreateLegacyConfigFile();
  const auto original = Glib::file_get_contents(config_file_path);
  EXPECT_FALSE(BottleConfigFile::matches_machine(target));
  EXPECT_EQ(Glib::file_get_contents(config_file_path), original);

  std::ofstream(config_file_path) << "[General\n";
  EXPECT_FALSE(BottleConfigFile::matches_machine(target));
  EXPECT_EQ(Glib::file_get_contents(config_file_path), "[General\n");
}

TEST_F(BottleConfigMigrationTest, EnvironmentValuesRoundTripWithoutInterpretingWindowsEscapes)
{
  auto config = BottleConfigFile::get_default_config(test_dir);
  config.env_vars = {{"GAME", R"(C:\Games\Example)"}, {"ESCAPES", R"(C:\temp\new\save)"}, {"UNC", R"(\\server\share\)"}, {"SPACES", "  keep  "}};
  for (int pass = 0; pass < 2; ++pass)
  {
    ASSERT_TRUE(BottleConfigFile::write_config_file(test_dir, config, {}));
    const auto [loaded, apps] = BottleConfigFile::read_config_file(test_dir);
    ASSERT_TRUE(loaded.load_error.empty()) << loaded.load_error;
    EXPECT_EQ(loaded.env_vars, config.env_vars);
    EXPECT_EQ(loaded.library.machine_id, config.library.machine_id);
  }
}

TEST_F(BottleConfigMigrationTest, RecoverLegacyUnescapedWindowsPathWithoutLosingShortcuts)
{
  std::ofstream(config_file_path) << "[General]\nConfigVersion=4\nName=Game\nMachineId=bf7d1d0e-3229-420e-b820-c6161bcc378c\n"
                                 << "[Wine]\nBinaryPath=\n[Logging]\nEnabled=false\nDebugLevel=1\n"
                                 << "[EnvironmentVariables]\nGAME=C:\\Games\\Example\n"
                                 << "[Application.0]\nName=Play\nCommand=play.exe\nId=one\n"
                                 << "[Favourites]\nApplications=custom:one;\n[Extra]\nOther=preserved\n";
  for (int pass = 0; pass < 2; ++pass)
  {
    const auto [config, apps] = BottleConfigFile::read_config_file(test_dir);
    ASSERT_TRUE(config.load_error.empty()) << config.load_error;
    ASSERT_EQ(config.env_vars.size(), 1u);
    EXPECT_EQ(config.env_vars.front().second, R"(C:\Games\Example)");
    EXPECT_EQ(apps.at(0).id, "one");
    EXPECT_TRUE(config.library.favourites.contains("custom:one"));
  }
  auto file = Glib::KeyFile::create();
  ASSERT_TRUE(file->load_from_file(config_file_path));
  EXPECT_EQ(file->get_string("EnvironmentVariables", "GAME"), R"(C:\Games\Example)");
  EXPECT_EQ(file->get_string("Extra", "Other"), "preserved");
}

TEST_F(BottleConfigMigrationTest, ShortcutEditorsRejectReplacedAndUnrelatedFolders)
{
  auto original = BottleConfigFile::get_default_config(test_dir);
  original.library.favourites.insert("custom:shared");
  std::map<int, ApplicationData> apps{{0, {"Editor", "", "notepad.exe", "shared"}}};
  ASSERT_TRUE(BottleConfigFile::write_config_file(test_dir, original, apps));
  const MachineIdentity target{original.library.machine_id, test_dir};
  BottleConfigData loaded;
  ASSERT_TRUE(BottleConfigFile::read_shortcuts(target, loaded, apps));
  auto copy = original;
  copy.library.machine_id = BottleConfigFile::new_id();
  ASSERT_TRUE(BottleConfigFile::write_config_file(test_dir, copy, apps));
  const auto before = Glib::file_get_contents(config_file_path);
  apps.at(0).command = "regedit.exe";
  EXPECT_FALSE(BottleConfigFile::write_shortcuts(target, loaded, apps));
  EXPECT_FALSE(BottleConfigFile::write_shortcuts(target, loaded, {}));
  EXPECT_FALSE(BottleConfigFile::read_shortcuts(target, loaded, apps));
  EXPECT_EQ(Glib::file_get_contents(config_file_path), before);

  fs::remove(config_file_path);
  EXPECT_FALSE(BottleConfigFile::read_shortcuts(target, loaded, apps));
  EXPECT_FALSE(BottleConfigFile::write_shortcuts(target, original, apps));
  EXPECT_FALSE(fs::exists(config_file_path));
}
