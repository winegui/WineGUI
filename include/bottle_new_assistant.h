/**
 * Copyright (c) 2019-2023 WineGUI
 *
 * \file    bottle_new_assistant.h
 * \brief   New Wine bottle assistant (Wizard with steps)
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

#include "bottle_types.h"
#include <array>
#include <gtkmm.h>
#include <map>

/**
 * \struct NewBottleStruct
 * \brief Custom struct for new bottle data information
 */
struct NewBottleStruct
{
  Glib::ustring name;
  std::string storage;
  BottleTypes::Windows windows_version = BottleTypes::Windows::Unknown;
  BottleTypes::Bit bit = BottleTypes::Bit::win32;
  Glib::ustring virtual_desktop_resolution;
  bool disable_gecko_mono = false;
  int cpu_core_limit = 0;
  BottleTypes::AudioDriver audio = BottleTypes::AudioDriver::pulseaudio;
  Glib::ustring wine_bin_path; /*!< Wine binary directory of the selected Wine runner (empty string = system Wine) */
};

/**
 * \class BottleNewAssistant
 * \brief New Wine Bottle GTK Assistant class
 */
class BottleNewAssistant : public Gtk::Window
{
public:
  void set_default_storage(const std::string& path);
  // Signals
  sigc::signal<void(const Glib::ustring&)> new_bottle_finished; /*!< Signal when New Bottle Assistant is finished with the new machine path */
  sigc::signal<void(Gtk::Window*)> manage_runners;              /*!< Signal when the manage wine runners button is clicked */

  BottleNewAssistant();

  sigc::signal<void(const NewBottleStruct&)> create_requested;
  void bottle_created();
  void creation_failed(const Glib::ustring& reason);
  void refresh_wine_runner_list();

private:
  enum class Step
  {
    Runner,
    Machine,
    Settings,
    Creating
  };
  Step step = Step::Runner;
  std::array<Gtk::Label, 4> step_labels{Gtk::Label("1  Wine Runner"), Gtk::Label("2  Machine"), Gtk::Label("3  Settings"), Gtk::Label("4  Creating")};
  Gtk::Stack pages;
  std::array<Gtk::Box, 4> step_pages;
  Gtk::Box actions{Gtk::Orientation::HORIZONTAL, 8};
  Gtk::Button cancel_button{"Cancel"};
  Gtk::Button back_button{"Back"};
  Gtk::Button next_button{"Next"};
  Gtk::Button manage_runners_button{"Manage"};
  Gtk::Label runner_notice{"This runner supports only 64-bit Windows machines."};
  Gtk::ComboBoxText windows_version_combobox;
  Gtk::ComboBoxText wine_runner_combobox;
  Gtk::ComboBoxText audio_driver_combobox;
  Gtk::CheckButton virtual_desktop_check{"Enable Virtual Desktop Window"};
  Gtk::CheckButton cpu_limit_check{"Limit CPU cores"};
  Gtk::SpinButton cpu_limit_spin;
  Gtk::CheckButton disable_gecko_mono_check{"Disable Gecko & Mono"};
  Gtk::Entry name_entry;
  Gtk::Entry storage_entry;
  Gtk::Button reset_storage;
  Gtk::Label storage_hint;
  std::string default_storage;
  void show_storage(const std::string& path);
  Gtk::Entry virtual_desktop_resolution_entry;
  Gtk::Spinner spinner;
  std::map<Glib::ustring, bool> runner_supports_win32_;

  void create_runner_page(Gtk::Box& page);
  void create_machine_page(Gtk::Box& page);
  void create_settings_page(Gtk::Box& page);
  void create_progress_page(Gtk::Box& page);
  void show_step(Step target);
  void advance();
  void reset();
  void refresh_windows_version_list();
  NewBottleStruct get_result();
};
