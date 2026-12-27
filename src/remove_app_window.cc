/**
 * Copyright (c) 2023-2025 WineGUI
 *
 * \file    remove_app_window.cc
 * \brief   Remove application shortcut for app list GTK3 window class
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
#include "remove_app_window.h"
#include "bottle_config_file.h"
#include "bottle_item.h"
#include "shortcut_label.h"
#include "window_keys.h"
#include <iostream>

/**
 * \brief Constructor
 * \param parent Reference to parent GTK Window
 */
RemoveAppWindow::RemoveAppWindow(Gtk::Window& parent)
    : vbox(Gtk::Orientation::VERTICAL, 12),
      hbox_buttons(Gtk::Orientation::HORIZONTAL, 8),
      select_all_button("Select all"),
      unselect_all_button("Deselect all"),
      remove_selected_button("Remove selected"),
      cancel_button("Cancel"),
      active_bottle_(nullptr)
{
  set_transient_for(parent);
  set_title("Remove Shortcuts");
  set_default_size(520, 360);
  set_modal(true);
  WindowKeys::close_on_escape(*this);
  vbox.set_margin(12);
  app_list_box.set_can_focus(true);
  app_list_box.set_selection_mode(Gtk::SelectionMode::MULTIPLE);
  app_list_box.set_vexpand(true);
  app_list_box.set_hexpand(true);
  app_list_box.set_halign(Gtk::Align::FILL);

  hbox_buttons.append(select_all_button);
  hbox_buttons.append(unselect_all_button);
  remove_selected_button.set_hexpand(true);
  remove_selected_button.set_halign(Gtk::Align::END);
  hbox_buttons.append(remove_selected_button);
  hbox_buttons.append(cancel_button);

  auto* hint = Gtk::make_managed<Gtk::Label>("Removing shortcuts leaves the applications installed.");
  hint->set_wrap(true);
  hint->set_xalign(0);
  vbox.append(*hint);
  auto scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
  scroll->set_child(app_list_box);
  scroll->set_has_frame(true);
  scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
  scroll->set_vexpand(true);
  vbox.append(*scroll);
  vbox.append(hbox_buttons);
  set_child(vbox);

  // Signals
  remove_selected_button.add_css_class("destructive-action");
  remove_selected_button.set_sensitive(false);
  app_list_box.signal_selected_rows_changed().connect(
      [this]()
      {
        auto count = app_list_box.get_selected_rows().size();
        remove_selected_button.set_sensitive(count > 0);
        remove_selected_button.set_label(count ? "Remove (" + std::to_string(count) + ")" : "Remove selected");
      });
  select_all_button.signal_clicked().connect(sigc::mem_fun(app_list_box, &Gtk::ListBox::select_all));
  unselect_all_button.signal_clicked().connect(sigc::mem_fun(app_list_box, &Gtk::ListBox::unselect_all));
  cancel_button.signal_clicked().connect(sigc::mem_fun(*this, &RemoveAppWindow::on_cancel_button_clicked));
  remove_selected_button.signal_clicked().connect(sigc::mem_fun(*this, &RemoveAppWindow::on_remove_selected_button_clicked));
  // Hide window instead of destroy
  signal_close_request().connect(
      [this]() -> bool
      {
        set_visible(false);
        return true; // stop default destroy
      },
      false);
}

/**
 * \brief Destructor
 */
RemoveAppWindow::~RemoveAppWindow()
{
}

/**
 * \brief Override show, which will load the app list
 */
void RemoveAppWindow::show_filtered(const Glib::ustring& query)
{
  displayed_ids.clear();
  // Clean-up
  auto child = app_list_box.get_first_child();
  while (child != nullptr)
  {
    auto next = child->get_next_sibling();
    app_list_box.remove(*child);
    child = next;
  }

  if (active_bottle_ != nullptr)
  {
    std::string prefix_path = active_bottle_->wine_location();
    // Read existing config data
    BottleConfigData bottle_config;
    std::map<int, ApplicationData> app_list;
    std::tie(bottle_config, app_list) = BottleConfigFile::read_config_file(prefix_path);
    for (const auto& [_, app_data] : app_list)
    {
      if (Glib::ustring(app_data.name + " " + app_data.description).casefold().find(query.casefold()) == Glib::ustring::npos)
        continue;
      auto& label = make_shortcut_label(app_data);
      label.set_margin(6);
      displayed_ids.push_back(app_data.id);
      app_list_box.append(label);
    }
  }
  if (displayed_ids.empty())
    return;
  set_title("Remove Shortcuts - " + active_bottle_->name());
  // Call parent present
  present();
  // Unselect items by default
  app_list_box.unselect_all();
}

/**
 * \brief Signal handler when a new bottle is set in the main window
 * \param[in] bottle Current active bottle
 */
void RemoveAppWindow::set_active_bottle(BottleItem* bottle)
{
  active_bottle_ = bottle;
}

/**
 * \brief Signal handler for resetting the active bottle to null
 */
void RemoveAppWindow::reset_active_bottle()
{
  active_bottle_ = nullptr;
}

/**
 * \brief Triggered when cancel button is clicked
 */
void RemoveAppWindow::on_cancel_button_clicked()
{
  set_visible(false);
}

/**
 * \brief Triggered when remove selected button is clicked
 */
void RemoveAppWindow::on_remove_selected_button_clicked()
{
  if (active_bottle_ != nullptr)
  {
    std::string prefix_path = active_bottle_->wine_location();
    // Read existing config data
    BottleConfigData bottle_config;
    std::map<int, ApplicationData> app_list;
    std::tie(bottle_config, app_list) = BottleConfigFile::read_config_file(prefix_path);
    std::vector<Gtk::ListBoxRow*> selected_for_removal = app_list_box.get_selected_rows();
    if (selected_for_removal.size() > 0)
    {
      for (const auto& app : selected_for_removal)
      {
        const auto& id = displayed_ids.at(app->get_index());
        std::erase_if(app_list, [&](const auto& pair) { return pair.second.id == id; });
      }

      // Save application to bottle config
      if (!BottleConfigFile::write_config_file(prefix_path, bottle_config, app_list))
      {
        error_dialog_.show_message("Could not save the machine configuration. The shortcuts were not removed.");
      }
      else
      {
        // Hide remove application window
        set_visible(false);
        // Trigger manager update & UI update
        config_saved.emit();
      }
    }
    else
    {
      error_dialog_.show_message("Select at least one shortcut to remove.");
    }
  }
  else
  {
    error_dialog_.show_message("Select a machine before removing shortcuts.");
    std::cout << "Error: No current Windows machine is set. Change won't be saved." << std::endl;
  }
}

void RemoveAppWindow::select_shortcut(const std::string& id)
{
  show_filtered("");
  for (size_t i = 0; i < displayed_ids.size(); ++i)
    if (displayed_ids[i] == id)
      app_list_box.select_row(*app_list_box.get_row_at_index(i));
}
