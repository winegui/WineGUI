/**
 * Copyright (c) 2023-2025 WineGUI
 *
 * \file    app_list_struct.h
 * \brief   Custom application data struct for bottle app list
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

#include <set>
#include <string>

/**
 * \struct ApplicationData
 * \brief Custom application data struct for bottle app list
 */
struct ApplicationData
{
  std::string name;
  std::string description;
  std::string command;
  std::string id{}; // Stable across edits and Application.N renumbering
};

// Portable settings stored with the machine. Launch history stays local to the user.
struct MachineLibrary
{
  std::string machine_id;
  std::set<std::string> favourites;
};

// Snapshot the identity of a machine independently of the GTK row lifetime.
struct MachineIdentity
{
  std::string machine_id;
  std::string prefix;
  bool operator==(const MachineIdentity&) const = default;
};
