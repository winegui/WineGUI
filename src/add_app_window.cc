/**
 * Copyright (c) 2023-2025 WineGUI
 *
 * \file    add_app_window.cc
 * \brief   Add new application shortcut for app list GTK3 window class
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
#include "add_app_window.h"
#include "bottle_config_file.h"
#include "bottle_item.h"
#include "gtkmm/filechooser.h"
#include "gtkmm/filechooserdialog.h"
#include "window_keys.h"
#include <filesystem>

/**
 * \brief Constructor
 * \param parent Reference to parent GTK Window
 */
AddAppWindow::AddAppWindow(Gtk::Window& parent)
    : vbox(Gtk::Orientation::VERTICAL, 12),
      hbox_buttons(Gtk::Orientation::HORIZONTAL, 8),
      name_label("Application name:"),
      description_label("Description:"),
      command_label("Command:"),
      select_executable_button("Browse…"),
      save_button("Save"),
      cancel_button("Cancel"),
      active_bottle_(nullptr)
{
  set_transient_for(parent);
  set_title("Add Shortcut");
  set_default_size(540, 190);
  set_modal(true);
  WindowKeys::close_on_escape(*this);

  set_default_values();

  create_layout();

  auto update_form = [this]
  {
    error_label.set_visible(false);
    save_button.set_sensitive(!command_entry.get_text().empty() && !name_entry.get_text().empty());
  };
  for (auto* entry : {&command_entry, &name_entry, &description_entry})
  {
    entry->set_activates_default(true);
    entry->signal_changed().connect(update_form);
  }
  update_form();
  select_executable_button.signal_clicked().connect(sigc::mem_fun(*this, &AddAppWindow::on_select_file));
  cancel_button.signal_clicked().connect(sigc::mem_fun(*this, &AddAppWindow::on_cancel_button_clicked));
  save_button.signal_clicked().connect(sigc::mem_fun(*this, &AddAppWindow::on_save_button_clicked));
  // Hide window instead of destroy
  signal_hide().connect([this] { edit_target_ = {}; });
  signal_close_request().connect(
      [this]() -> bool
      {
        set_visible(false);
        set_default_values();
        return true; // stop default destroy
      },
      false);
}

/**
 * \brief Destructor
 */
AddAppWindow::~AddAppWindow()
{
}

void AddAppWindow::create_layout()
{
  vbox.set_margin(12);
  add_app_grid.set_column_spacing(12);
  add_app_grid.set_row_spacing(8);
  select_executable_button.set_tooltip_text("Select an executable");
  description_entry.set_placeholder_text("Optional");
  error_label.set_wrap(true);
  error_label.set_xalign(0);
  error_label.add_css_class("error");
  error_label.set_visible(false);

  name_label.set_halign(Gtk::Align::END);
  description_label.set_halign(Gtk::Align::END);
  command_label.set_halign(Gtk::Align::END);
  name_entry.set_hexpand(true);
  description_entry.set_hexpand(true);
  command_entry.set_hexpand(true);

  add_app_grid.attach(command_label, 0, 0);
  add_app_grid.attach(command_entry, 1, 0);
  add_app_grid.attach(select_executable_button, 2, 0);
  add_app_grid.attach(name_label, 0, 1);
  add_app_grid.attach(name_entry, 1, 1, 2);
  add_app_grid.attach(description_label, 0, 2);
  add_app_grid.attach(description_entry, 1, 2, 2);
  add_app_grid.set_hexpand(true);
  add_app_grid.set_vexpand(true);
  add_app_grid.set_halign(Gtk::Align::FILL);

  hbox_buttons.set_halign(Gtk::Align::END);
  save_button.add_css_class("suggested-action");
  hbox_buttons.append(cancel_button);
  hbox_buttons.append(save_button);

  vbox.append(add_app_grid);
  vbox.append(error_label);
  vbox.append(hbox_buttons);
  set_child(vbox);
  set_default_widget(save_button);
}

/**
 * \brief Signal handler when a new bottle is set in the main window
 * \param[in] bottle Current active bottle
 */
void AddAppWindow::set_active_bottle(BottleItem* bottle)
{
  active_bottle_ = bottle;
}

/**
 * \brief Signal handler for resetting the active bottle to null
 */
void AddAppWindow::reset_active_bottle()
{
  active_bottle_ = nullptr;
}

void AddAppWindow::open(ApplicationData app)
{
  if (!active_bottle_)
    return;
  edit_target_ = PinnedMachine(active_bottle_->identity());
  editing_id = app.id;
  set_title((editing_id.empty() ? "Add Shortcut - " : "Edit Shortcut - ") + active_bottle_->name());
  error_label.set_visible(false);
  name_entry.set_text(app.name);
  description_entry.set_text(app.description);
  command_entry.set_text(app.command);
  present();
  command_entry.grab_focus();
}

void AddAppWindow::set_default_values()
{
  name_entry.set_text("");
  description_entry.set_text("");
  command_entry.set_text("");
}

/**
 * \brief Triggered when select file button is clicked
 */
void AddAppWindow::on_select_file()
{
  auto dialog = Gtk::FileDialog::create();
  dialog->set_title("Please choose a file");
  dialog->set_modal(true);
  {
    if (active_bottle_ != nullptr)
    {
      auto folder = Gio::File::create_for_path(active_bottle_->wine_c_drive());
      if (!folder->get_path().empty())
      {
        dialog->set_initial_folder(folder);
      }
    }
  }

  // Filters
  const auto filters = Gio::ListStore<Gtk::FileFilter>::create();
  auto filter_win = Gtk::FileFilter::create();
  filter_win->set_name("Windows Executable/MSI Installer");
  filter_win->add_mime_type("application/x-ms-dos-executable");
  filter_win->add_mime_type("application/x-msi");
  filters->append(filter_win);
  auto filter_any = Gtk::FileFilter::create();
  filter_any->set_name("Any file");
  filter_any->add_pattern("*");
  filters->append(filter_any);
  // Set the filters
  dialog->set_filters(filters);

  dialog->open(*this,
               [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result)
               {
                 try
                 {
                   const auto file = dialog->open_finish(result);
                   command_entry.set_text(file->get_path());
                   if (name_entry.get_text().empty())
                     name_entry.set_text(std::filesystem::path(file->get_path()).stem().string());
                 }
                 catch (const Gtk::DialogError& err)
                 {
                   // Do nothing
                 }
                 catch (const Glib::Error& err)
                 {
                   // Do nothing
                 }
               });
}

/**
 * \brief Triggered when cancel button is clicked
 */
void AddAppWindow::on_cancel_button_clicked()
{
  set_visible(false);
}

/**
 * \brief Triggered when save button is clicked
 */
void AddAppWindow::on_save_button_clicked()
{
  if (active_bottle_ && active_bottle_->identity() == edit_target_.identity())
  {
    // Check if all fields are filled-in
    if (name_entry.get_text().empty() || command_entry.get_text().empty())
    {
      error_label.set_text("Enter an application name and command.");
      error_label.set_visible(true);
      (command_entry.get_text().empty() ? command_entry : name_entry).grab_focus();
    }
    else
    {
      // Read existing config data
      BottleConfigData bottle_config;
      std::map<int, ApplicationData> app_list;
      if (!BottleConfigFile::read_shortcuts(edit_target_, bottle_config, app_list))
      {
        error_label.set_text("The original machine is unavailable. Refresh and reopen the shortcut.");
        error_label.set_visible(true);
        return;
      }

      int new_index = (!app_list.empty()) ? std::prev(app_list.end())->first + 1 : 0;
      // Append new app
      ApplicationData new_app;
      new_app.name = name_entry.get_text();
      new_app.description = description_entry.get_text();
      new_app.command = command_entry.get_text();
      if (!editing_id.empty())
      {
        auto found = std::find_if(app_list.begin(), app_list.end(), [this](const auto& pair) { return pair.second.id == editing_id; });
        if (found == app_list.end())
        {
          error_label.set_text("This shortcut no longer exists. Close and refresh.");
          error_label.set_visible(true);
          return;
        }
        new_index = found->first;
        new_app.id = editing_id;
      }
      else
      {
        new_app.id = BottleConfigFile::new_id();
      }
      app_list[new_index] = new_app;

      // Save application to bottle config
      if (!BottleConfigFile::write_shortcuts(edit_target_, bottle_config, app_list))
      {
        error_label.set_text("Could not save the machine configuration.");
        error_label.set_visible(true);
      }
      else
      {
        // Hide new application window
        set_visible(false);
        // Reset entry fields
        set_default_values();
        // Trigger manager update & UI update
        config_saved.emit();
      }
    }
  }
  else
  {
    error_label.set_text("The original machine is unavailable. Refresh and reopen the shortcut.");
    error_label.set_visible(true);
  }
}
