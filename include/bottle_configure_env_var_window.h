/**
 * Copyright (c) 2024-2025 WineGUI
 *
 * \file    bottle_configure_env_var_window.h
 * \brief   Configure bottle environment variables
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

#include <gtkmm.h>

// Forward declaration
class BottleItem;
struct BottleConfigData;

/**
 * \class EnvVarModelRow
 * \brief custom model row for bottle environment variable (key/value)
 */
class EnvVarModelRow : public Glib::Object
{
public:
  Glib::ustring name;
  Glib::ustring value;

  static Glib::RefPtr<EnvVarModelRow> create(const Glib::ustring& env_name, const Glib::ustring& env_value)
  {
    return Glib::make_refptr_for_instance<EnvVarModelRow>(new EnvVarModelRow(env_name, env_value));
  }

protected:
  EnvVarModelRow(const Glib::ustring& env_name, const Glib::ustring& env_value) : name(env_name), value(env_value)
  {
  }
};

/**
 * \class BottleConfigureEnvVarWindow
 * \brief Add new application GTK Window class for the bottle environment variable
 */
class BottleConfigureEnvVarWindow : public Gtk::Window
{
public:
  // Signals
  sigc::signal<void(const BottleConfigData&)> config_saved; /*!< bottle config is saved signal */

  explicit BottleConfigureEnvVarWindow(Gtk::Window& parent);
  virtual ~BottleConfigureEnvVarWindow();

  void set_active_bottle(BottleItem* bottle);
  void reset_active_bottle();

protected:
  // Child widgets
  Gtk::Box vbox;         /*!< main vertical box */
  Gtk::Box hbox_buttons; /*!< variable and dialog actions */

  Gtk::Button add_button;    /*!< Add button */
  Gtk::Button remove_button; /*!< Remove button */
  Gtk::Button save_button;   /*!< Save button */
  Gtk::Button cancel_button; /*!< Cancel button */

  Gtk::ScrolledWindow m_ScrolledWindow;
  Gtk::ColumnView m_ColumnView;
  Glib::RefPtr<Gio::ListStore<EnvVarModelRow>> env_var_store_;
  Glib::RefPtr<Gtk::SingleSelection> env_var_selection_model_;

private:
  DialogWindow error_dialog_{*this, DialogWindow::DialogType::ERROR};
  DialogWindow shortcut_warning_;

  MachineIdentity edit_target_;
  BottleItem* active_bottle_; /*!< Current active bottle */

  // Signal handlers
  void on_add_button_clicked();
  void on_remove_button_clicked();
  void on_save_button_clicked();
  void on_cancel_button_clicked();

  // Private methods
  void on_setup_env_var_cell(const Glib::RefPtr<Gtk::ListItem>& list_item, bool is_name);
  void bind_name_cell(const Glib::RefPtr<Gtk::ListItem>& list_item);
  void bind_value_cell(const Glib::RefPtr<Gtk::ListItem>& list_item);
  void load_environment_variables_from_config();
};
