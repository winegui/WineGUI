/**
 * Copyright (c) 2019-2023 WineGUI
 *
 * \file    bottle_edit_window.h
 * \brief   Wine bottle edit window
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
#include "dialog_window.h"

#include "bottle_types.h"
#include "busy_dialog.h"
#include "machine_icon.h"
#include <gtkmm.h>

using std::string;

// Forward declaration
class BottleItem;

/**
 * \struct UpdateBottleStruct
 * \brief Custom struct for bottle update data information
 */
struct UpdateBottleStruct
{
  MachineIdentity target;
  MachineIcon::Change icon;
  Glib::ustring name;
  Glib::ustring folder_name;
  Glib::ustring wine_bin_path;
  Glib::ustring description;
  BottleTypes::Windows windows_version = BottleTypes::Windows::Unknown;
  Glib::ustring virtual_desktop_resolution;
  BottleTypes::AudioDriver audio = BottleTypes::AudioDriver::pulseaudio;
  bool is_debug_logging = false;
  int debug_log_level = 0;
  bool enable_dxvk_hud = false;
  bool enable_gallium_hud = false;
  bool enable_mangohud = false;
  bool use_wine64 = false;
  int cpu_core_limit = 0;
};

/**
 * \class BottleEditWindow
 * \brief Edit Wine bottle GTK Window class
 */
class BottleEditWindow : public Gtk::Window
{
public:
  // Signals
  sigc::signal<void()> configure_environment_variables;  /*!< configure environment variables signal */
  sigc::signal<void(UpdateBottleStruct&)> update_bottle; /*!< save button clicked signal */
  sigc::signal<void(Gtk::Window*)> remove_bottle;        /*!< remove button clicked signal */
  sigc::signal<void(Gtk::Window*)> manage_runners;       /*!< manage wine runners button clicked signal */

  explicit BottleEditWindow(Gtk::Window& parent);
  virtual ~BottleEditWindow();

  void show();
  void set_active_bottle(BottleItem* bottle);
  void reset_active_bottle();
  void sync_hud_controls(const std::vector<std::pair<std::string, std::string>>& variables, bool changed_only);
  void bottle_removed();
  void refresh_wine_runner_list();

  // Signal handlers
  virtual void on_bottle_updated();

protected:
  // Child widgets
  Gtk::Box vbox;         /*!< main vertical box */
  Gtk::Box hbox_buttons; /*!< box for buttons */
  Gtk::Notebook tabs;
  Gtk::Grid general_grid;
  Gtk::Grid performance_grid;
  Gtk::Grid advanced_grid;

  Gtk::Label name_label;                              /*!< name label */
  Gtk::Label folder_name_label;                       /*!< folder name label */
  Gtk::Label wine_runner_label;                       /*!< wine runner label */
  Gtk::Label wine_bin_path_label;                     /*!< wine binary path label */
  Gtk::Label windows_version_label;                   /*!< windows version label */
  Gtk::Label audio_driver_label;                      /*!< audio driver label */
  Gtk::Label virtual_desktop_resolution_label;        /*!< virtual desktop resolution label */
  Gtk::Label log_level_label;                         /*!< log level label */
  Gtk::Label description_label;                       /*!< description label */
  Gtk::Label environment_variables_label;             /*!< environment variables label */
  Gtk::Label hud_label;                               /*!< HUD overlay label */
  Gtk::Entry name_entry;                              /*!< name input field */
  Gtk::Entry folder_name_entry;                       /*!< folder name input field */
  Gtk::Entry wine_bin_path_entry;                     /*!< wine binary path input field */
  Gtk::Entry virtual_desktop_resolution_entry;        /*!< virtual desktop resolution input field */
  Gtk::ComboBoxText wine_runner_combobox;             /*!< wine runner selection combobox */
  Gtk::ComboBoxText windows_version_combobox;         /*!< windows version combobox */
  Gtk::ComboBoxText audio_driver_combobox;            /*!< audio driver combobox */
  Gtk::CheckButton virtual_desktop_check;             /*!< virtual desktop checkbox */
  Gtk::CheckButton enable_logging_check;              /**!< debug logging checkbox */
  Gtk::CheckButton use_wine64_check;                  /*!< use wine64 binary checkbox */
  Gtk::Label cpu_core_limit_label;                    /*!< CPU affinity setting label */
  Gtk::CheckButton cpu_core_limit_check;              /*!< enable CPU affinity limiting */
  Gtk::SpinButton cpu_core_limit_spin;                /*!< requested maximum logical CPUs */
  Gtk::Box hbox_cpu_core_limit;                       /*!< CPU affinity controls */
  Gtk::Box hbox_hud_checks;                           /*!< box for the HUD overlay checkboxes */
  Gtk::CheckButton dxvk_hud_check;                    /*!< DXVK HUD overlay checkbox */
  Gtk::CheckButton gallium_hud_check;                 /*!< Gallium (Mesa) HUD overlay checkbox */
  Gtk::CheckButton mangohud_check;                    /*!< MangoHud overlay checkbox */
  Gtk::ComboBoxText log_level_combobox;               /*!< log level combobox */
  Gtk::ScrolledWindow description_scrolled_window;    /*!< description scrolled window */
  Gtk::TextView description_text_view;                /*!< description text view */
  Gtk::Button configure_environment_variables_button; /*!< configure environment variables button */
  Gtk::Button manage_runners_button;                  /*!< manage wine runners button */
  Gtk::Button wine_bin_path_button;                   /*!< choose wine bin path button */
  Gtk::Button save_button;                            /*!< save button */
  Gtk::Button cancel_button;                          /*!< cancel button */
  Gtk::Button delete_button;                          /*!< delete button */
  BusyDialog busy_dialog;                             /*!< Busy dialog, when the user should wait until install is finished */
private:
  DialogWindow error_dialog_{*this, DialogWindow::DialogType::ERROR};

  // Signal handlers
  void on_cancel_button_clicked();
  void on_save_button_clicked();
  void on_wine_runner_changed();
  void on_select_wine_bin_path();
  void on_virtual_desktop_toggle();
  void on_debug_logging_toggle();
  void on_cpu_core_limit_toggle();

  // Member functions
  void create_layout();
  void set_custom_path_visible(bool visible);
  void virtual_desktop_resolution_sensitive(bool sensitive);
  void log_level_sensitive(bool sensitive);
  void cpu_core_limit_sensitive(bool sensitive);

  Gtk::Image icon_preview_;
  Gtk::Button reset_icon_{"Reset"};
  MachineIcon::Change icon_change_;
  void choose_icon();
  void preview_windows_icon();

  MachineIdentity edit_target_;
  Gtk::Label target_notice_{"This machine is no longer available. Refresh or reopen Edit Machine."};
  bool saving_ = false;
  void update_target_actions();
  bool check_target();

  BottleItem* active_bottle_; /*!< Current active bottle */
};
