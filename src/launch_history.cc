/**
 * Copyright (c) 2019-2025 WineGUI
 *
 * \file    launch_history.cc
 * \brief   Per-machine launch history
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
#include <algorithm>
#include <nlohmann/json.hpp>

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

  void read_history(const Json& state, std::vector<string>& history, std::map<string, double>& times)
  {
    history = state.value("recent", std::vector<string>{});
    times = state.value("times", std::map<string, double>{});
  }

  void save_history(Json& state, const std::vector<string>& history, const std::map<string, double>& times)
  {
    state["recent"] = history;
    state["times"] = Json::object();

    // Drop timestamps for applications that have fallen out of the recent list.
    for (const auto& key : history)
      if (times.contains(key))
        state["times"][key] = times.at(key);
  }
}

void MainWindow::load_launch_history(const string& machine_id)
{
  // Clear the previous machine's state even if the new machine has no usable history.
  history_path.clear();
  history.clear();
  launch_times.clear();

  if (!general_config_data_.remember_recent_apps || !g_uuid_string_is_valid(machine_id.c_str()))
    return;

  const auto dir = Glib::build_filename(g_get_user_state_dir(), "winegui");
  if (g_mkdir_with_parents(dir.c_str(), 0700) != 0)
    return;

  history_path = Glib::build_filename(dir, machine_id + ".json");

  try
  {
    read_history(read_state(history_path), history, launch_times);
  }
  catch (const std::exception& e)
  {
    history_path.clear();
    history.clear();
    launch_times.clear();
    std::cerr << "Cannot read WineGUI history: " << e.what() << std::endl;
  }
}

void MainWindow::save_launch_history()
{
  if (history_path.empty() || !general_config_data_.remember_recent_apps)
    return;

  try
  {
    Json state = Json::object();
    save_history(state, history, launch_times);
    write_state(history_path, state);
  }
  catch (const std::exception& e)
  {
    show_warning_message(e.what());
  }
}

void MainWindow::forget_pending_launches(const string& key)
{
  // An empty key cancels all pending history updates for the selected machine.
  std::erase_if(pending_history,
                [&](const auto& entry)
                {
                  const auto launch = entry.lock();
                  return !launch || (launch->path == history_path && (key.empty() || launch->key == key));
                });
}

void MainWindow::record_launch(const string& path, const string& key, double started)
{
  try
  {
    // The user may have switched machines while the launcher was running.
    // Merge into the history file captured when the launch started.
    auto state = read_state(path);
    std::vector<string> keys;
    std::map<string, double> times;
    read_history(state, keys, times);

    // A long-running launcher can finish after a more recent one.
    if (times.contains(key) && times.at(key) >= started)
      return;

    // Order entries by start time. Older records without timestamps go last.
    std::erase(keys, key);
    auto next = std::ranges::find_if(keys, [&](const string& other) { return !times.contains(other) || times.at(other) < started; });
    keys.insert(next, key);

    if (keys.size() > 10)
      keys.resize(10);
    times[key] = started;
    save_history(state, keys, times);

    // Only refresh the dashboard if it still shows the machine that launched the app.
    if (path == history_path && selected_machine())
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
