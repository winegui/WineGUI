// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "bottle_config_file.h"
#include "helper.h"
#include <algorithm>
#include <filesystem>
#include <glibmm/fileutils.h>
#include <glibmm/miscutils.h>

// One atomic path record per machine. Missing drives never cause records to be pruned.
class CustomMachines
{
public:
  explicit CustomMachines(std::filesystem::path directory = std::filesystem::path(Glib::get_user_config_dir()) / "winegui" / "machines")
      : directory_(std::move(directory))
  {
  }

  void save(const MachineIdentity& machine) const
  {
    if (!BottleConfigFile::matches_machine(machine) || !std::filesystem::path(machine.prefix).is_absolute())
      throw std::runtime_error("Could not verify the custom machine folder.");
    std::filesystem::create_directories(directory_);
    try
    {
      Glib::file_set_contents((directory_ / machine.machine_id).string(), machine.prefix);
    }
    catch (const Glib::Error& error)
    {
      throw std::runtime_error(error.what());
    }
  }

  bool contains(const MachineIdentity& machine) const
  {
    if (!g_uuid_string_is_valid(machine.machine_id.c_str()))
      return false;
    const auto record = directory_ / machine.machine_id;
    return std::filesystem::exists(record) && read(record) == machine.prefix;
  }

  void erase(const MachineIdentity& machine) const
  {
    if (contains(machine))
      std::filesystem::remove(directory_ / machine.machine_id);
  }

  void append_available(std::vector<std::string>& paths) const
  {
    namespace fs = std::filesystem;
    if (!fs::exists(directory_))
      return;
    std::vector<std::string> available;
    for (const auto& entry : fs::directory_iterator(directory_))
    {
      const auto id = entry.path().filename().string();
      if (!g_uuid_string_is_valid(id.c_str()))
        continue;
      const auto path = read(entry.path());
      if (!fs::path(path).is_absolute() || !Helper::is_wine_prefix_initialized(path) || !BottleConfigFile::matches_machine({id, path}))
        continue;
      if (std::ranges::none_of(paths,
                               [&](const auto& existing)
                               {
                                 std::error_code error;
                                 return fs::equivalent(existing, path, error);
                               }))
        available.push_back(path);
    }
    std::ranges::sort(available);
    paths.insert(paths.end(), available.begin(), available.end());
  }

private:
  static std::string read(const std::filesystem::path& record)
  {
    try
    {
      return Glib::file_get_contents(record.string());
    }
    catch (const Glib::Error& error)
    {
      throw std::runtime_error(error.what());
    }
  }

  std::filesystem::path directory_;
};
