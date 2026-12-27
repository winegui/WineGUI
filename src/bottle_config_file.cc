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
#include <fcntl.h>
#include <filesystem>
#include <glibmm.h>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace
{
  // The caller starts with a fresh UUID. Return true if we need to save it
  // because the machine has no valid ID on disk.
  bool read_library(Glib::KeyFile& file, MachineLibrary& library)
  {
    const auto id = file.has_key("General", "MachineId") ? file.get_value("General", "MachineId") : Glib::ustring{};
    const bool assigned = !g_uuid_string_is_valid(id.c_str());
    if (assigned)
      file.set_string("General", "MachineId", library.machine_id);
    else
      library.machine_id = id.raw();

    // A malformed optional list must not discard the rest of the machine configuration.
    if (file.has_group("Favourites") && file.has_key("Favourites", "Applications"))
    {
      try
      {
        for (const auto& key : file.get_string_list("Favourites", "Applications"))
          library.favourites.insert(key.raw());
      }
      catch (const Glib::Error& error)
      {
        std::cerr << "Could not read favourites: " << error.what() << std::endl;
      }
    }

    return assigned;
  }

  void set_favourites(Glib::KeyFile& file, const std::set<std::string>& favourites)
  {
    const std::vector<Glib::ustring> keys(favourites.begin(), favourites.end());
    file.set_string_list("Favourites", "Applications", keys);
  }

  bool prune_missing_shortcuts(MachineLibrary& library, const std::set<std::string>& ids)
  {
    constexpr std::string_view prefix = "custom:";
    return std::erase_if(library.favourites, [&](const auto& key) { return key.starts_with(prefix) && !ids.contains(key.substr(prefix.size())); }) !=
           0;
  }

  // A copy can sort before its source. Only trust the saved folder name
  // when a sibling still has the same UUID. A move keeps its history.
  bool is_machine_copy(const std::filesystem::path& prefix,
                       const std::string& id,
                       const std::filesystem::path& folder,
                       const BottleConfigFile::MachineOwners& owners)
  {
    namespace fs = std::filesystem;
    fs::path source;

    if (const auto owner = owners.find(id); owner != owners.end())
      source = owner->second;
    else
    {
      // MachineFolder comes from the INI file. Only accept a single sibling name.
      if (folder.empty() || folder == prefix.filename() || folder != folder.filename() || folder == "." || folder == "..")
        return false;

      source = prefix.parent_path() / folder;
      std::error_code error;
      if (!fs::is_regular_file(source / "winegui.ini", error))
        return false;
      if (!BottleConfigFile::matches_machine({id, source.string()}))
        return false;
    }

    // Two paths can point to one machine. Two distinct machines, however,
    // need separate configuration files before we can change either UUID.
    if (fs::equivalent(source, prefix))
      return false;

    if (fs::is_symlink(prefix / "winegui.ini") || fs::equivalent(prefix / "winegui.ini", source / "winegui.ini"))
      throw std::runtime_error("A copied machine needs its own independent winegui.ini.");

    return true;
  }
}

std::string BottleConfigFile::new_id()
{
  auto* uuid = g_uuid_string_random();
  std::string id(uuid);
  g_free(uuid);
  return id;
}

// A saved inode number alone can be reused after a restore. Pin the entry for
// deletion, or the directory behind a symlink when editing its configuration.
struct PinnedMachine::Handle
{
  Handle(const std::string& path, Mode mode)
      : fd(open(path.c_str(), O_PATH | O_CLOEXEC | (mode == Mode::Entry ? O_NOFOLLOW : O_DIRECTORY))),
        mode(mode)
  {
  }
  ~Handle()
  {
    if (fd >= 0)
      close(fd);
  }
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  int fd;
  Mode mode;
};

PinnedMachine::PinnedMachine(const MachineIdentity& target, Mode mode) : target_(target), handle_(std::make_shared<Handle>(target.prefix, mode))
{
}

bool PinnedMachine::matches() const
{
  struct stat pinned{}, current{};
  if (!handle_ || fstat(handle_->fd, &pinned) != 0)
    return false;
  const int flags = handle_->mode == Mode::Entry ? AT_SYMLINK_NOFOLLOW : 0;
  return fstatat(AT_FDCWD, target_.prefix.c_str(), &current, flags) == 0 && current.st_dev == pinned.st_dev && current.st_ino == pinned.st_ino &&
         BottleConfigFile::matches_machine(target_);
}

// Unlike loading a machine, checking an edit target must never initialise or migrate a file.
bool BottleConfigFile::matches_machine(const MachineIdentity& target)
{
  if (target.prefix.empty() || !g_uuid_string_is_valid(target.machine_id.c_str()))
    return false;

  try
  {
    auto file = Glib::KeyFile::create();
    return file->load_from_file(Glib::build_filename(target.prefix, "winegui.ini")) &&
           file->get_string("General", "MachineId").raw() == target.machine_id;
  }
  catch (const Glib::Error&)
  {
    return false;
  }
}

// A clone keeps the shortcut IDs. Check the owning machine before reading
// (which can initialise a missing configuration) and again before saving.
bool BottleConfigFile::read_shortcuts(const PinnedMachine& target, BottleConfigData& config, std::map<int, ApplicationData>& apps)
{
  if (!target.matches())
    return false;

  std::tie(config, apps) = read_config_file(target.identity().prefix);
  return config.load_error.empty() && config.library.machine_id == target.identity().machine_id &&
         std::ranges::none_of(apps, [](const auto& app) { return app.second.id.empty(); });
}

bool BottleConfigFile::write_shortcuts(const PinnedMachine& target, const BottleConfigData& config, const std::map<int, ApplicationData>& apps)
{
  return config.library.machine_id == target.identity().machine_id && target.matches() && write_config_file(target.identity().prefix, config, apps);
}

// Change only the favourite list, retaining other settings, comments and shortcut IDs.
bool BottleConfigFile::write_favourites(const std::string& prefix_path, const MachineLibrary& library)
{
  const auto path = Glib::build_filename(prefix_path, "winegui.ini");
  try
  {
    auto file = Glib::KeyFile::create();
    file->load_from_file(path, Glib::KeyFile::Flags::KEEP_COMMENTS | Glib::KeyFile::Flags::KEEP_TRANSLATIONS);
    if (library.machine_id.empty() || file->get_string("General", "MachineId").raw() != library.machine_id)
      return false;

    set_favourites(*file, library.favourites);
    return file->save_to_file(path);
  }
  catch (const Glib::Error& error)
  {
    std::cerr << "Could not save favourites: " << error.what() << std::endl;
    return false;
  }
}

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
  if (!bottle_config.load_error.empty())
    return false;

  bool success = false;
  std::string file_path = Glib::build_filename(prefix_path, "winegui.ini");
  try
  {
    auto keyfile = Glib::KeyFile::create();
    keyfile->set_integer("General", "ConfigVersion", CONFIG_VERSION_CURRENT);
    const auto& id = bottle_config.library.machine_id;
    keyfile->set_string("General", "MachineId", g_uuid_string_is_valid(id.c_str()) ? id : new_id());
    keyfile->set_string("General", "MachineFolder", Glib::path_get_basename(prefix_path));
    keyfile->set_string("General", "Name", bottle_config.name);
    keyfile->set_string("General", "Description", bottle_config.description);

    keyfile->set_string("Wine", "BinaryPath", bottle_config.wine_bin_path);
    keyfile->set_boolean("Wine", "UseWine64", bottle_config.use_wine64);
    keyfile->set_integer("Performance", "CpuCoreLimit", bottle_config.cpu_core_limit);
    keyfile->set_boolean("Logging", "Enabled", bottle_config.logging_enabled);
    keyfile->set_integer("Logging", "DebugLevel", bottle_config.debug_log_level);

    for (const auto& [key, value] : bottle_config.env_vars)
    {
      keyfile->set_string("EnvironmentVariables", key, value);
    }

    // Renumber the INI groups after deletions. Favourites and history follow
    // the stable application ID even when the group number changes.
    std::set<std::string> ids;
    for (int i = 0; const auto& [_, app_data] : app_list)
    {
      std::string group_name = "Application." + std::to_string(i);
      keyfile->set_string(group_name, "Name", app_data.name);
      keyfile->set_string(group_name, "Description", app_data.description);
      keyfile->set_string(group_name, "Command", app_data.command);

      const auto app_id = app_data.id.empty() ? new_id() : app_data.id;
      keyfile->set_string(group_name, "Id", app_id);
      ids.insert(app_id);
      i++;
    }

    auto library = bottle_config.library;
    prune_missing_shortcuts(library, ids);
    set_favourites(*keyfile, library.favourites);
    success = keyfile->save_to_file(file_path);
  }
  catch (const Glib::Error& ex)
  {
    std::cerr << "Error: Exception while saving key file: " << ex.what() << std::endl;
  }
  return success;
}

/**
 * \brief Load the machine configuration and persist any necessary migrations.
 * \param prefix_path Wine prefix path
 * \param owners Optional map of machine IDs to prefixes seen during this discovery pass
 * \return Machine settings and custom applications
 */
std::tuple<BottleConfigData, std::map<int, ApplicationData>> BottleConfigFile::read_config_file(const std::string& prefix_path, MachineOwners* owners)
{
  std::string file_path = Glib::build_filename(prefix_path, "winegui.ini");

  BottleConfigData bottle_config = get_default_config(prefix_path);
  std::map<int, ApplicationData> app_list;

  auto failed_read = [&](const std::string& reason)
  {
    // Drop partial results, including generated IDs. Keep this machine visible
    // but do not use defaults to launch programs or rewrite its configuration.
    bottle_config = get_default_config(prefix_path);
    bottle_config.library = {};
    bottle_config.load_error = "Could not read winegui.ini. Repair the file and refresh the machine.\n" + reason;
    app_list.clear();
    std::cerr << file_path << ": " << reason << std::endl;
  };

  try
  {
    // Only initialise a genuinely absent file. A dangling symlink or an
    // inaccessible path must not be replaced with a default configuration.
    if (!std::filesystem::exists(std::filesystem::symlink_status(file_path)))
    {
      if (!write_config_file(prefix_path, bottle_config, app_list))
        bottle_config.library.machine_id.clear();
    }
    else
    {
      if (!std::filesystem::is_regular_file(file_path))
        throw std::runtime_error("Expected a regular configuration file.");

      auto keyfile = Glib::KeyFile::create();
      keyfile->load_from_file(file_path, Glib::KeyFile::Flags::KEEP_COMMENTS | Glib::KeyFile::Flags::KEEP_TRANSLATIONS);

      const int config_version = detect_config_version(keyfile);
      if (config_version < CONFIG_VERSION_LEGACY || config_version > CONFIG_VERSION_CURRENT)
        throw std::runtime_error("Unsupported configuration version " + std::to_string(config_version) + ".");

      bool needs_save = migrate_config(keyfile, config_version);

      const auto description = [&](const Glib::ustring& group)
      { return keyfile->has_key(group, "Description") ? keyfile->get_string(group, "Description") : Glib::ustring{}; };

      bottle_config.name = keyfile->get_string("General", "Name");
      bottle_config.description = description("General");
      bottle_config.wine_bin_path = keyfile->get_string("Wine", "BinaryPath");

      // Keep the defaults if a hand-edited file omits either optional setting.
      if (keyfile->has_group("Wine") && keyfile->has_key("Wine", "UseWine64"))
        bottle_config.use_wine64 = keyfile->get_boolean("Wine", "UseWine64");
      if (keyfile->has_group("Performance") && keyfile->has_key("Performance", "CpuCoreLimit"))
        bottle_config.cpu_core_limit = std::max(0, keyfile->get_integer("Performance", "CpuCoreLimit"));

      bottle_config.logging_enabled = keyfile->get_boolean("Logging", "Enabled");
      bottle_config.debug_log_level = keyfile->get_integer("Logging", "DebugLevel");
      bottle_config.config_version = config_version;

      auto& library = bottle_config.library;
      bool assigned_machine_id = read_library(*keyfile, library);

      // Check the previous folder before updating it. A copy needs its own
      // launch history but keeps the original shortcuts and favourites.
      const auto folder = Glib::path_get_basename(prefix_path);
      const auto previous = keyfile->has_key("General", "MachineFolder") ? keyfile->get_string("General", "MachineFolder").raw() : std::string{};
      if (owners && !assigned_machine_id && is_machine_copy(prefix_path, library.machine_id, previous, *owners))
      {
        library.machine_id = new_id();
        keyfile->set_string("General", "MachineId", library.machine_id);
        assigned_machine_id = true;
      }

      if ((owners || needs_save) && previous != folder && !std::filesystem::is_symlink(prefix_path))
      {
        keyfile->set_string("General", "MachineFolder", folder);
        needs_save = true;
      }

      if (keyfile->has_group("EnvironmentVariables"))
      {
        auto keys = keyfile->get_keys("EnvironmentVariables");
        for (const auto& key : keys)
        {
          try
          {
            bottle_config.env_vars.emplace_back(key, keyfile->get_string("EnvironmentVariables", key));
          }
          catch (const Glib::KeyFileError& error)
          {
            // Previous versions wrote raw Windows paths. Recover invalid escape
            // sequences literally and rewrite them using the normal string codec.
            if (error.code() != Glib::KeyFileError::Code::INVALID_VALUE)
              throw;

            const auto value = keyfile->get_value("EnvironmentVariables", key);
            keyfile->set_string("EnvironmentVariables", key, value);
            bottle_config.env_vars.emplace_back(key, value);
            needs_save = true;
          }
        }
      }

      // Track which rows receive a new ID so a failed save can discard only those IDs.
      std::set<std::string> ids;
      std::vector<int> assigned_ids;
      auto groups = keyfile->get_groups();
      for (int i = 0; Glib::ustring group : groups)
      {
        if (std::string(group).starts_with("Application"))
        {
          app_list.insert(
              std::pair<int, ApplicationData>(i, {keyfile->get_string(group, "Name"), description(group), keyfile->get_string(group, "Command")}));
          auto& app = app_list.at(i);
          if (keyfile->has_key(group, "Id"))
            app.id = keyfile->get_string(group, "Id");

          if (app.id.empty() || !ids.insert(app.id).second)
          {
            app.id = new_id();
            ids.insert(app.id);
            keyfile->set_string(group, "Id", app.id);
            assigned_ids.push_back(i);
          }
          i++;
        }
      }

      const bool pruned = prune_missing_shortcuts(library, ids);
      if (pruned)
        set_favourites(*keyfile, library.favourites);

      // Commit migrations only after every required field has been read.
      // Saving the loaded key file preserves comments and unrelated settings.
      bool saved = true;
      if (needs_save || assigned_machine_id || !assigned_ids.empty() || pruned)
      {
        try
        {
          keyfile->set_integer("General", "ConfigVersion", CONFIG_VERSION_CURRENT);
          saved = keyfile->save_to_file(file_path);
        }
        catch (const Glib::Error& error)
        {
          saved = false;
          std::cerr << "Could not persist machine library: " << error.what() << std::endl;
        }
      }

      if (saved)
        bottle_config.config_version = CONFIG_VERSION_CURRENT;

      // A transient ID must never become a persisted favourite or launch reference.
      if (!saved && assigned_machine_id)
        library.machine_id.clear();
      if (!saved)
        for (int index : assigned_ids)
          app_list.at(index).id.clear();
    }
  }
  catch (const Glib::Error& ex)
  {
    failed_read(ex.what());
  }
  catch (const std::runtime_error& ex)
  {
    failed_read(ex.what());
  }

  if (owners && !bottle_config.library.machine_id.empty())
    owners->try_emplace(bottle_config.library.machine_id, prefix_path);

  return std::make_tuple(bottle_config, app_list);
}

/**
 * \brief Detect config version from keyfile
 * \param keyfile Glib KeyFile reference
 * \return Config version number (1 for legacy, 2+ for versioned)
 */
int BottleConfigFile::detect_config_version(Glib::RefPtr<Glib::KeyFile>& keyfile)
{
  if (!keyfile->has_key("General", "ConfigVersion"))
    return CONFIG_VERSION_LEGACY;
  return keyfile->get_integer("General", "ConfigVersion");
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
  config.library.machine_id = new_id();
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
  }

  // Released versions through v4 used set_value(). Even valid escapes in
  // C:\temp\new\save are literal. Development builds with a MachineId may
  // already use set_string(), so leave their encoded values alone.
  if (from_version < 5 && keyfile->has_group("EnvironmentVariables"))
  {
    const bool development = from_version == 4 && keyfile->has_key("General", "MachineId");

    // KeyFile can return a key more than once. Encode its effective value once.
    const auto keys = keyfile->get_keys("EnvironmentVariables");
    for (const auto& key : std::set<Glib::ustring>(keys.begin(), keys.end()))
    {
      const auto raw = keyfile->get_value("EnvironmentVariables", key).raw();

      // A single backslash after the drive letter or UNC server name
      // identifies a raw path even when every escape is valid to GLib.
      const bool raw_drive = raw.size() >= 3 && g_ascii_isalpha(raw[0]) && raw[1] == ':' && raw[2] == '\\' && (raw.size() == 3 || raw[3] != '\\');

      const auto share = raw.find('\\', 2);
      const bool raw_unc = raw.starts_with("\\\\") && share != std::string::npos && share > 2 && share + 1 < raw.size() && raw[share + 1] != '\\';

      if (!development || raw_drive || raw_unc)
        keyfile->set_string("EnvironmentVariables", key, raw);
    }
  }

  // The reader assigns and validates machine and application IDs for v5 and
  // repairs missing IDs in current files. Save all changes in one operation.
  return from_version != CONFIG_VERSION_CURRENT;
}
