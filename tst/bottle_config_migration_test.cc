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
