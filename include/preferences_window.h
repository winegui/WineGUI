/**
 * Copyright (c) 2019-2023 WineGUI
 *
 * \file    preferences_window.h
 * \brief   WineGUI Application preferences window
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

#include "dialog_window.h"

#include "general_config_struct.h"
#include <adwaita.h>
#include <gtkmm.h>

/**
 * \class PreferencesWindow
 * \brief WineGUI preferences GTK Window class
 */
class PreferencesWindow : public Gtk::Window
{
public:
  // Signals
  sigc::signal<void()> config_saved; /*!< config is saved signal */

  explicit PreferencesWindow(Gtk::Window& parent);
  virtual ~PreferencesWindow();

  void show();
  static void apply_color_scheme(ColorScheme scheme);

protected:
  // Child widgets
  Gtk::Box vbox;         /*!< main vertical box */
  Gtk::Box hbox_buttons; /*!< box for buttons */

  // The Adwaita preference groups own their rows.
  AdwEntryRow* default_folder_entry = nullptr;
  AdwSwitchRow* display_default_wine_machine_switch = nullptr;
  AdwSwitchRow* enable_logging_stderr_switch = nullptr;
  AdwSwitchRow* show_machine_header_switch = nullptr;
  AdwSwitchRow* large_toolbar_buttons_switch = nullptr;
  AdwSwitchRow* remember_recent_apps_switch = nullptr;
  AdwSwitchRow* check_for_updates_switch = nullptr;
  Gtk::Button select_folder_button; /*!< Select folder button */
  Gtk::Button save_button;          /*!< Save button */
  Gtk::Button cancel_button;        /*!< Cancel button */

private:
  DialogWindow error_dialog_{*this, DialogWindow::DialogType::ERROR};

  ColorScheme saved_scheme_ = ColorScheme::System;
  ColorScheme selected_scheme_ = ColorScheme::System;
  Gtk::ToggleButton system_button{"System"};
  Gtk::ToggleButton light_button{"Light"};
  Gtk::ToggleButton dark_button{"Dark"};
  void add_color_scheme_row(AdwPreferencesGroup* group);

  // Signal handlers
  void on_select_folder();
  void on_cancel_button_clicked();
  void on_save_button_clicked();
};
