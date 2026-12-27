/**
 * Copyright (c) 2019-2025 WineGUI
 *
 * \file    launch_history.cc
 * \brief   Per-machine favourites and launch history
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
#include "main_window.h"
#include <fcntl.h>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <sys/stat.h>

namespace
{
  using Json = nlohmann::json;

  Json read_state(const string& path)
  {
    if (path.empty() || !Glib::file_test(path, Glib::FileTest::EXISTS))
      return Json::object();
    return Json::parse(Glib::file_get_contents(path));
  }

  void write_state(const string& path, const Json& value)
  {
    if (path.empty())
      return;
    Glib::file_set_contents(path, value.dump());
  }

  void read_history(const Json& state, std::vector<string>& history, std::map<string, int64_t>& times)
  {
    history = state.value("recent", std::vector<string>{});
    times = state.value("times", std::map<string, int64_t>{});
  }

  void save_history(Json& state, const std::vector<string>& history, const std::map<string, int64_t>& times)
  {
    state["recent"] = history;
    state["times"] = Json::object();
    for (const auto& key : history)
      if (times.contains(key))
        state["times"][key] = times.at(key);
  }
}

void MainWindow::load_library(const string& prefix)
{
  library_path.clear();
  favourites.clear();
  history.clear();
  launch_times.clear();
  // A directory keeps its identity on rename. A cloned prefix gets a new directory.
  struct statx info{};
  if (statx(AT_FDCWD, prefix.c_str(), 0, STATX_INO | STATX_BTIME, &info) != 0)
    return;
  const auto dir = Glib::build_filename(g_get_user_state_dir(), "winegui");
  if (g_mkdir_with_parents(dir.c_str(), 0700) != 0)
    return;
  auto id = std::to_string(info.stx_dev_major) + "-" + std::to_string(info.stx_dev_minor) + "-" + std::to_string(info.stx_ino) + "-" +
            std::to_string(info.stx_btime.tv_sec) + "-" + std::to_string(info.stx_btime.tv_nsec);
  library_path = Glib::build_filename(dir, id + ".json");
  try
  {
    const auto state = read_state(library_path);
    favourites = state.value("favourites", std::set<string>{});
    if (general_config_data_.remember_recent_apps)
      read_history(state, history, launch_times);
  }
  catch (const std::exception& e)
  {
    library_path.clear();
    std::cerr << "Cannot read WineGUI history: " << e.what() << std::endl;
  }
}

void MainWindow::save_library()
{
  try
  {
    if (library_path.empty())
    {
      show_warning_message("Unable to save favourites or history for this machine.");
      return;
    }
    // Favourites remain editable while launch history is disabled.
    auto state = read_state(library_path);
    state["favourites"] = favourites;
    if (general_config_data_.remember_recent_apps)
      save_history(state, history, launch_times);
    write_state(library_path, state);
  }
  catch (const std::exception& e)
  {
    show_warning_message(e.what());
  }
}

void MainWindow::record_launch(const string& path, const string& key)
{
  try
  {
    auto state = read_state(path);
    std::vector<string> keys;
    std::map<string, int64_t> times;
    read_history(state, keys, times);
    std::erase(keys, key);
    keys.insert(keys.begin(), key);
    if (keys.size() > 10)
      keys.resize(10);
    times[key] = g_get_real_time() / G_USEC_PER_SEC;
    save_history(state, keys, times);
    if (path == library_path && selected_machine())
    {
      read_history(state, history, launch_times);
      render_recent();
    }
    write_state(path, state);
  }
  catch (const std::exception& e)
  {
    std::cerr << "Unable to record WineGUI launch: " << e.what() << std::endl;
  }
}
