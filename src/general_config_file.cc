/**
 * Copyright (c) 2022-2025 WineGUI
 *
 * \file    general_config_file.cc
 * \brief   WineGUI Configuration file supporting methods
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
#include "general_config_file.h"
#include "project_config.h"
#include <giomm.h>
#include <glibmm.h>
#include <iostream>
#include <type_traits>

GeneralConfigFile::GeneralConfigFile() = default;
GeneralConfigFile::~GeneralConfigFile() = default;

/**
 * \brief Get singleton instance
 * \return GeneralConfigFile reference (singleton)
 */
GeneralConfigFile& GeneralConfigFile::get_instance()
{
  static GeneralConfigFile instance;
  return instance;
}

/**
 * \brief Write generic config file to disk
 * \param general_config Generic configuration data struct
 * \return true if successfully written, otherwise false
 */
bool GeneralConfigFile::write_config_file(const GeneralConfigData& general_config)
{
  bool success = false;

  // Startup handles migration before preferences are saved here.
  std::vector<std::string> config_dirs{Glib::get_user_config_dir(), "winegui"};
  std::string config_location = Glib::build_path(G_DIR_SEPARATOR_S, config_dirs);
  std::string config_file_path = Glib::build_filename(config_location, "config.ini");

  try
  {
    auto keyfile = Glib::KeyFile::create();
    keyfile->set_string("General", "DefaultFolder", general_config.default_folder);
    keyfile->set_boolean("General", "DisplayDefaultWineMachine", general_config.display_default_wine_machine);
    keyfile->set_boolean("General", "EnableLoggingStderr", general_config.enable_logging_stderr);
    keyfile->set_boolean("General", "CheckForUpdatesStartup", general_config.check_for_updates_startup);
    keyfile->set_boolean("General", "RememberRecentApps", general_config.remember_recent_apps);

    const auto scheme = general_config.color_scheme;
    keyfile->set_string("General", "ColorScheme", scheme == ColorScheme::Light ? "light" : scheme == ColorScheme::Dark ? "dark" : "system");
    keyfile->set_boolean("General", "ShowMachineHeader", general_config.show_machine_header);
    keyfile->set_boolean("General", "LargeToolbarButtons", general_config.large_toolbar_buttons);

    success = keyfile->save_to_file(config_file_path);
  }
  catch (const Glib::Error& ex)
  {
    std::cerr << "Error: Exception while writing key file: " << ex.what() << std::endl;
  }

  return success;
}

/**
 * \brief Read generic config file from disk
 * \return Generic Config data
 */
GeneralConfigData GeneralConfigFile::read_config_file()
{
  const std::vector<std::string> config_dirs{Glib::get_user_config_dir(), "winegui"};
  std::string config_location = Glib::build_path(G_DIR_SEPARATOR_S, config_dirs);
  std::string config_file_path = Glib::build_filename(config_location, "config.ini");
  const std::vector<std::string> prefix_dirs{Glib::get_user_data_dir(), "winegui", "prefixes"};
  std::string default_prefix_folder = Glib::build_path(G_DIR_SEPARATOR_S, prefix_dirs);

  if (!Glib::file_test(config_location, Glib::FileTest::IS_DIR))
  {
    Glib::RefPtr<Gio::File> directory = Gio::File::create_for_path(config_location);
    if (directory)
      directory->make_directory_with_parents();
  }

  // Use the legacy prefix folder as the default if it still contains machines.
  std::string final_default_prefix_folder = config_and_folder_migration(config_file_path, default_prefix_folder);

  // Start with defaults so older files can omit newer preferences.
  struct GeneralConfigData general_config;
  general_config.default_folder = final_default_prefix_folder;
  general_config.display_default_wine_machine = true;
  general_config.enable_logging_stderr = true;

  // The build setting supplies the default until a saved preference overrides it.
  if (std::string(CHECK_FOR_UPDATE) == "OFF")
  {
    general_config.check_for_updates_startup = false;
  }
  else
  {
    general_config.check_for_updates_startup = true;
  }

  if (!Glib::file_test(config_file_path, Glib::FileTest::IS_REGULAR))
  {
    GeneralConfigFile::write_config_file(general_config);
  }
  else
  {
    try
    {
      auto keyfile = Glib::KeyFile::create();
      keyfile->load_from_file(config_file_path);

      // A malformed preference must not reset other settings or rewrite the file.
      auto read = [&](const char* key, auto& setting)
      {
        try
        {
          if (!keyfile->has_key("General", key))
            return;

          if constexpr (std::is_same_v<std::decay_t<decltype(setting)>, bool>)
            setting = keyfile->get_boolean("General", key);
          else
            setting = keyfile->get_string("General", key);
        }
        catch (const Glib::Error& error)
        {
          std::cerr << "Ignoring invalid preference " << key << ": " << error.what() << std::endl;
        }
      };

      std::string scheme;
      read("ColorScheme", scheme);
      if (scheme == "light")
        general_config.color_scheme = ColorScheme::Light;
      else if (scheme == "dark")
        general_config.color_scheme = ColorScheme::Dark;

      read("ShowMachineHeader", general_config.show_machine_header);
      read("LargeToolbarButtons", general_config.large_toolbar_buttons);
      read("RememberRecentApps", general_config.remember_recent_apps);
      read("DefaultFolder", general_config.default_folder);
      read("DisplayDefaultWineMachine", general_config.display_default_wine_machine);
      read("EnableLoggingStderr", general_config.enable_logging_stderr);
      read("CheckForUpdatesStartup", general_config.check_for_updates_startup);
    }
    catch (const Glib::Error& ex)
    {
      std::cerr << "Error: Exception while reading config file: " << ex.what() << std::endl;
    }
  }

  return general_config;
}

/**
 * \brief Migration code from old to new location.
 * \param config_file_path_new The new config file path
 * \param default_prefix_folder_new The new prefix folder location
 * \return The final default bottle prefix folder location
 */
std::string GeneralConfigFile::config_and_folder_migration(const std::string& config_file_path_new, const std::string& default_prefix_folder_new)
{
  std::string final_default_prefix_folder = default_prefix_folder_new; // set default prefix folder first

  const std::vector<std::string> config_dirs_old{Glib::get_home_dir(), ".winegui"};
  std::string config_location_old = Glib::build_path(G_DIR_SEPARATOR_S, config_dirs_old);
  std::string config_file_path_old = Glib::build_filename(config_location_old, "config.ini");
  std::string winetricks_file_path_old = Glib::build_filename(config_location_old, "winetricks");
  std::string winetricks_file_path_bak_old = Glib::build_filename(config_location_old, "winetricks.bak");

  const std::vector<std::string> prefix_dirs_old{Glib::get_home_dir(), ".winegui", "prefixes"};
  std::string default_prefix_folder_old = Glib::build_path(G_DIR_SEPARATOR_S, prefix_dirs_old);

  if (Glib::file_test(config_location_old, Glib::FileTest::IS_DIR))
  {
    // Move only the preferences file to the XDG configuration directory.
    if (Glib::file_test(config_file_path_old, Glib::FileTest::IS_REGULAR))
    {
      bool has_error = false;
      try
      {
        Glib::RefPtr<Gio::File> file_to_move = Gio::File::create_for_path(config_file_path_old);
        if (!file_to_move)
          std::cerr << "Error: Gio::File::create_for_path() returned an empty pointer." << std::endl;
        else
          file_to_move->move(Gio::File::create_for_path(config_file_path_new));
        std::cout << "INFO: Config file is moved successfully!" << std::endl;
      }
      catch (const Gio::Error& ex)
      {
        has_error = true;
        std::cerr << "Error: Migration failed. Could not copy existing config file to new location, error: " << ex.what() << std::endl;
      }
      catch (const Glib::Error& ex)
      {
        has_error = true;
        std::cerr << "Error: Migration failed. Could not copy existing config file to new location, error: " << ex.what() << std::endl;
      }

      // If both files exist after a failed move, the configuration at the new location wins.
      if (has_error)
      {
        if (Glib::file_test(config_file_path_new, Glib::FileTest::IS_REGULAR))
        {
          if (!Gio::File::create_for_path(config_file_path_old)->remove())
            std::cerr << "Warn: Could not remove the old config.ini file." << std::endl;
        }
      }
    }

    // Remove the obsolete Winetricks script and its backup.
    if (Glib::file_test(winetricks_file_path_old, Glib::FileTest::IS_REGULAR))
    {
      if (!Gio::File::create_for_path(winetricks_file_path_old)->remove())
        std::cerr << "Warn: Could not remove old winetrick file." << std::endl;
    }

    if (Glib::file_test(winetricks_file_path_bak_old, Glib::FileTest::IS_REGULAR))
    {
      if (!Gio::File::create_for_path(winetricks_file_path_bak_old)->remove())
        std::cerr << "Warn: Could not remove old winetrick.bak file." << std::endl;
    }

    // TODO: Warn users before retiring support for the legacy prefix directory.

    // Moving prefixes would break shortcuts that still refer to their original paths.
    if (Glib::file_test(default_prefix_folder_old, Glib::FileTest::IS_DIR))
    {
      try
      {
        Glib::RefPtr<Gio::File> old_folder = Gio::File::create_for_path(default_prefix_folder_old);
        if (!old_folder)
        {
          std::cerr << "Error: Gio::File::create_for_path() returned an empty pointer." << std::endl;
        }
        else
        {
          Glib::RefPtr<Gio::FileEnumerator> enumerator = old_folder->enumerate_children();
          if (!enumerator)
          {
            std::cerr << "Error: Gio::File::enumerate_children() returned an empty pointer." << std::endl;
          }
          else
          {
            int folder_count = 0;
            while (auto file_info = enumerator->next_file())
            {
              if (file_info->get_file_type() == Gio::FileType::DIRECTORY)
                folder_count++;
            }

            if (folder_count > 0)
              final_default_prefix_folder = default_prefix_folder_old; // Keep using the old location, just to be safe
          }
        }
      }
      catch (const Gio::Error& ex)
      {
        std::cerr << "Error: Migration check failed. Unable to inspect old prefix folder, error: " << ex.what() << std::endl;
      }
      catch (const Glib::FileError& ex)
      {
        std::cerr << "Error: Migration check failed. Unable to inspect old prefix folder, error: " << ex.what() << std::endl;
      }
    }
  }

  return final_default_prefix_folder;
}
