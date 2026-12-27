/**
 * Copyright (c) 2022-2026 WineGUI
 *
 * \file    bottle_config_file.h
 * \brief   Wine bottle config file helper class
 * \author  Melroy van den Berg <webmaster1989@gmail.com>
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
#pragma once

#include "app_list_struct.h"
#include <glibmm/keyfile.h>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

/**
 * \struct BottleConfigData
 * \brief Custom bottle config data struct for bottle config file
 */
struct BottleConfigData
{
  std::string name;
  std::string description;
  std::string wine_bin_path;
  bool use_wine64 = false; /*!< Use the wine64 binary instead of wine */
  int cpu_core_limit = 0;  /*!< Maximum logical CPUs for Wine processes; 0 disables affinity limiting */
  bool logging_enabled = false;
  int debug_log_level = 0;
  std::vector<std::pair<std::string, std::string>> env_vars;
  int config_version = 0;
  MachineLibrary library;
  std::string load_error; // A failed read must never be saved as a complete configuration.
};

// Keep the original folder alive while a dialog is open, even if its path is reused.
class PinnedMachine
{
public:
  enum class Mode
  {
    Directory,
    Entry
  };

  PinnedMachine() = default;
  explicit PinnedMachine(const MachineIdentity& target, Mode mode = Mode::Directory);
  bool matches() const;
  const MachineIdentity& identity() const
  {
    return target_;
  }

private:
  struct Handle;
  MachineIdentity target_;
  std::shared_ptr<Handle> handle_;
};

/**
 * \class BottleConfigFile
 * \brief Bottle Config file helper methods
 */
class BottleConfigFile
{
public:
  // Singleton
  static BottleConfigFile& get_instance();
  static bool
  write_config_file(const std::string& prefix_path, const BottleConfigData& bottle_config, const std::map<int, ApplicationData>& app_list);
  using MachineOwners = std::map<std::string, std::string>; // UUID to prefix, scoped to one discovery pass
  static std::tuple<BottleConfigData, std::map<int, ApplicationData>> read_config_file(const std::string& prefix_path,
                                                                                       MachineOwners* owners = nullptr);
  static bool read_shortcuts(const PinnedMachine& target, BottleConfigData& config, std::map<int, ApplicationData>& apps);
  static bool write_shortcuts(const PinnedMachine& target, const BottleConfigData& config, const std::map<int, ApplicationData>& apps);
  static bool matches_machine(const MachineIdentity& target);
  static bool write_favourites(const std::string& prefix_path, const MachineLibrary& library);
  static std::string new_id();
  static BottleConfigData get_default_config(const std::string& prefix_path);

private:
  BottleConfigFile();
  ~BottleConfigFile();
  BottleConfigFile(const BottleConfigFile&) = delete;
  BottleConfigFile& operator=(const BottleConfigFile&) = delete;

  static constexpr int CONFIG_VERSION_CURRENT = 5;
  static constexpr int CONFIG_VERSION_LEGACY = 1;

  static int detect_config_version(Glib::RefPtr<Glib::KeyFile>& keyfile);
  static bool migrate_config(Glib::RefPtr<Glib::KeyFile>& keyfile, int from_version);
};
