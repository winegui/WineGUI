/**
 * Copyright (c) 2025 WineGUI
 *
 * \file    create_shortcut_window.h
 * \brief   Create menu or desktop shortcuts (.desktop files) for applications Window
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
#include "busy_dialog.h"

#include <atomic>
#include <gtkmm.h>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// Forward declaration
class BottleItem;

/**
 * \class CreateShortcutWindow
 * \brief List of bottle applications, each offering a one-click "To Menu" / "To Desktop" host shortcut
 */
class CreateShortcutWindow : public Gtk::Window
{
public:
  explicit CreateShortcutWindow(Gtk::Window& parent);
  virtual ~CreateShortcutWindow();

  void set_active_bottle(BottleItem* bottle);
  void reset_active_bottle();
  void set_applications(const std::vector<ApplicationData>& applications);
  void show();
  bool on_create_clicked(const ApplicationData& app, bool to_desktop);

protected:
  // Child widgets
  Gtk::Box vbox;                       /*!< main vertical box */
  Gtk::Label description_label;        /*!< explanation label */
  Gtk::ScrolledWindow scrolled_window; /*!< scrolled window around the app list */
  Gtk::ListBox app_list_box;           /*!< list of applications */
  Gtk::Button close_button;            /*!< close button */
  BusyDialog preparation_dialog_;      /*!< Progress while private GE-Proton support is prepared */

private:
  BottleItem* active_bottle_;                 /*!< Current active bottle */
  std::vector<ApplicationData> applications_; /*!< Applications to show in the list */
  Glib::Dispatcher preparation_finished_;
  std::unique_ptr<std::thread> preparation_thread_;
  std::atomic<bool> preparation_cancelled_{false};
  std::mutex preparation_mutex_;
  std::string preparation_error_;
  std::pair<ApplicationData, bool> pending_shortcut_;

  // Signal handlers
  void on_close_button_clicked();
  void show_creation_error(const Glib::ustring& detail);
  bool create_shortcut(const ApplicationData& app, bool to_desktop);
  void on_preparation_finished();

  // Member functions
  void clear_list();
  void populate_list();
};
