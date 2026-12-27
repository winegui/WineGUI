/**
 * Copyright (c) 2022-2026 WineGUI
 *
 * \file    bottle_config_file.cc
 * \brief   Wine bottle config file helper class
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
#include "bottle_config_file.h"
#include "helper.h"
#include <algorithm>
#include <glibmm.h>
#include <iostream>
#include <set>
#include <string>

/// Meyers BottleConfigFile
BottleConfigFile::BottleConfigFile() = default;
/// Destructor
BottleConfigFile::~BottleConfigFile() = default;

/**
 * \brief Get singleton instance
 * \return BottleConfigFile reference (singleton)
 */
BottleConfigFile& BottleConfigFile::get_instance()
{
  static BottleConfigFile instance;
  return instance;
}

/**
 * \brief Write config file to disk
 * \param prefix_path Wine prefix path
 * \param bottle_config Configuration data struct
 * \param app_list Custom list of applications for this bottle
 * \return true if successfully written, otherwise false
 */
bool BottleConfigFile::write_config_file(const std::string& prefix_path,
                                         const BottleConfigData& bottle_config,
                                         const std::map<int, ApplicationData>& app_list)
{
  bool success = false;
  std::string file_path = Glib::build_filename(prefix_path, "winegui.ini");
  try
  {
    auto keyfile = Glib::KeyFile::create();
    keyfile->set_integer("General", "ConfigVersion", CONFIG_VERSION_CURRENT);
    keyfile->set_string("General", "Name", bottle_config.name);
    keyfile->set_string("General", "Description", bottle_config.description);
    keyfile->set_string("Wine", "BinaryPath", bottle_config.wine_bin_path);
    keyfile->set_boolean("Wine", "UseWine64", bottle_config.use_wine64);
    keyfile->set_integer("Performance", "CpuCoreLimit", bottle_config.cpu_core_limit);
    keyfile->set_boolean("Logging", "Enabled", bottle_config.logging_enabled);
    keyfile->set_integer("Logging", "DebugLevel", bottle_config.debug_log_level);
    // Iterate over the key/value environment variable pairs (if present)
    for (const auto& [key, value] : bottle_config.env_vars)
    {
      keyfile->set_value("EnvironmentVariables", key, value);
    }
    // Save custom application list (if present)
    for (int i = 0; const auto& [_, app_data] : app_list)
    {
      // Instead of reusing the key, we will reindex if needed (starting from 0)
      std::string group_name = "Application." + std::to_string(i);
      keyfile->set_string(group_name, "Name", app_data.name);
      keyfile->set_string(group_name, "Description", app_data.description);
      keyfile->set_string(group_name, "Command", app_data.command);
      if (!app_data.id.empty())
        keyfile->set_string(group_name, "Id", app_data.id);
      else
      {
        auto uuid = g_uuid_string_random();
        keyfile->set_string(group_name, "Id", uuid);
        g_free(uuid);
      }
      i++;
    }

    success = keyfile->save_to_file(file_path);
  }
  catch (const Glib::Error& ex)
  {
    std::cerr << "Error: Exception while loading key file: " << ex.what() << std::endl;
    // will return default values
  }
  return success;
}

/**
 * \brief Read wine bottle config file from disk
 * \param prefix_path Wine prefix path
 * \return Tuple of: 1. Wine Bottle Config data 2. Application list
 */
std::tuple<BottleConfigData, std::map<int, ApplicationData>> BottleConfigFile::read_config_file(const std::string& prefix_path)
{
  std::string file_path = Glib::build_filename(prefix_path, "winegui.ini");

  BottleConfigData bottle_config = get_default_config(prefix_path);
  std::map<int, ApplicationData> app_list;

  // Check if config file exists
  if (!Glib::file_test(file_path, Glib::FileTest::IS_REGULAR))
  {
    // Config file doesn't exist, make a new file with default configs, return default config data below
    BottleConfigFile::write_config_file(prefix_path, bottle_config, app_list);
  }
  else
  {
    // Config file exists, read it
    try
    {
      auto keyfile = Glib::KeyFile::create();
      keyfile->load_from_file(file_path, Glib::KeyFile::Flags::KEEP_COMMENTS | Glib::KeyFile::Flags::KEEP_TRANSLATIONS);

      int config_version = detect_config_version(keyfile);
      bool needs_save = migrate_config(keyfile, config_version);

      bottle_config.name = keyfile->get_string("General", "Name");
      bottle_config.description = keyfile->get_string("General", "Description");
      bottle_config.wine_bin_path = keyfile->get_string("Wine", "BinaryPath");
      // Tolerate a missing key (eg. a hand-edited config): throwing here would discard the whole
      // config file, including the name, description, environment variables and application list
      if (keyfile->has_group("Wine") && keyfile->has_key("Wine", "UseWine64"))
        bottle_config.use_wine64 = keyfile->get_boolean("Wine", "UseWine64");
      if (keyfile->has_group("Performance") && keyfile->has_key("Performance", "CpuCoreLimit"))
        bottle_config.cpu_core_limit = std::max(0, keyfile->get_integer("Performance", "CpuCoreLimit"));
      bottle_config.logging_enabled = keyfile->get_boolean("Logging", "Enabled");
      bottle_config.debug_log_level = keyfile->get_integer("Logging", "DebugLevel");
      bottle_config.config_version = CONFIG_VERSION_CURRENT;

      // Retrieve environment variables (if present)
      if (keyfile->has_group("EnvironmentVariables"))
      {
        auto keys = keyfile->get_keys("EnvironmentVariables");
        for (Glib::ustring key : keys)
        {
          bottle_config.env_vars.emplace_back(std::pair<std::string, std::string>(key, keyfile->get_string("EnvironmentVariables", key)));
        }
      }

      // Retrieve applications (if present)
      std::set<std::string> ids;
      bool assigned_ids = false;
      auto groups = keyfile->get_groups();
      for (int i = 0; Glib::ustring group : groups)
      {
        if (std::string(group).starts_with("Application"))
        {
          app_list.insert(std::pair<int, ApplicationData>(
              i, {keyfile->get_string(group, "Name"), keyfile->get_string(group, "Description"), keyfile->get_string(group, "Command")}));
          auto& app = app_list.at(i);
          if (keyfile->has_key(group, "Id"))
            app.id = keyfile->get_string(group, "Id");
          if (app.id.empty() || !ids.insert(app.id).second)
          {
            auto uuid = g_uuid_string_random();
            app.id = uuid;
            g_free(uuid);
            ids.insert(app.id);
            keyfile->set_string(group, "Id", app.id);
            assigned_ids = true;
          }
          i++;
        }
      }

      // Preserve unrelated keys and comments when only assigning shortcut IDs.
      bool saved = true;
      if (assigned_ids && !needs_save)
      {
        try
        {
          saved = keyfile->save_to_file(file_path);
        }
        catch (const Glib::Error& error)
        {
          saved = false;
          std::cerr << "Could not persist shortcut IDs: " << error.what() << std::endl;
        }
      }
      // Save config if migration was needed
      if (needs_save)
        saved = write_config_file(prefix_path, bottle_config, app_list);
      // A transient ID must never become a persisted favourite or launch reference.
      if (!saved && assigned_ids)
      {
        for (auto& [_, app] : app_list)
          app.id.clear();
      }
    }
    catch (const Glib::Error& ex)
    {
      std::cerr << "Error: Exception while loading config file: " << ex.what() << std::endl;
      // Lets write a new config file and return the default values below
      BottleConfigFile::write_config_file(prefix_path, bottle_config, app_list);
    }
  }

  return std::make_tuple(bottle_config, app_list);
}

/**
 * \brief Detect config version from keyfile
 * \param keyfile Glib KeyFile reference
 * \return Config version number (1 for legacy, 2+ for versioned)
 */
int BottleConfigFile::detect_config_version(Glib::RefPtr<Glib::KeyFile>& keyfile)
{
  try
  {
    return keyfile->get_integer("General", "ConfigVersion");
  }
  catch (const Glib::Error&)
  {
    return CONFIG_VERSION_LEGACY; // v1
  }
}

/**
 * \brief Get default configuration values
 * \param prefix_path Wine prefix path
 * \return BottleConfigData with default values
 */
BottleConfigData BottleConfigFile::get_default_config(const std::string& prefix_path)
{
  BottleConfigData config;
  if (Helper::is_default_wine_bottle(prefix_path))
  {
    config.name = "Default Wine machine";
  }
  else
  {
    config.name = Helper::get_folder_name(prefix_path);
  }
  config.description = "";
  config.wine_bin_path = "";
  config.use_wine64 = false;
  config.cpu_core_limit = 0;
  config.logging_enabled = false;
  config.debug_log_level = 1;
  config.config_version = CONFIG_VERSION_CURRENT;
  return config;
}

/**
 * \brief Migrate config from one version to current version
 * \param keyfile Glib KeyFile reference
 * \param from_version Current version of the config file
 * \return true if migrations were applied and file needs saving
 */
bool BottleConfigFile::migrate_config(Glib::RefPtr<Glib::KeyFile>& keyfile, int from_version)
{
  int current_version = from_version;

  if (current_version < 2)
  {
    std::cout << "Migrating config from version " << current_version << " to version 2..." << std::endl;
    if (!keyfile->has_group("Wine") || !keyfile->has_key("Wine", "BinaryPath"))
    {
      keyfile->set_string("Wine", "BinaryPath", "");
    }
    current_version = 2;
  }

  if (current_version < 3)
  {
    std::cout << "Migrating config from version " << current_version << " to version 3..." << std::endl;
    // The wine64 opt-in was added in version 3; default it to false (use the plain wine binary)
    if (!keyfile->has_group("Wine") || !keyfile->has_key("Wine", "UseWine64"))
    {
      keyfile->set_boolean("Wine", "UseWine64", false);
    }
    current_version = 3;
  }

  if (current_version < 4)
  {
    std::cout << "Migrating config from version " << current_version << " to version 4..." << std::endl;
    if (!keyfile->has_group("Performance") || !keyfile->has_key("Performance", "CpuCoreLimit"))
      keyfile->set_integer("Performance", "CpuCoreLimit", 0);
    // cppcheck-suppress unreadVariable
    current_version = 4;
  }

  // Always write version if it doesn't match current
  if (from_version != CONFIG_VERSION_CURRENT)
  {
    keyfile->set_integer("General", "ConfigVersion", CONFIG_VERSION_CURRENT);
    std::cout << "Config migration completed. New version: " << CONFIG_VERSION_CURRENT << std::endl;
    return true;
  }

  return false;
}
