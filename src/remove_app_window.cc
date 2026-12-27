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
#include <iostream>

/**
 * \brief Constructor
 * \param parent Reference to parent GTK Window
 */
RemoveAppWindow::RemoveAppWindow(Gtk::Window& parent)
    : vbox(Gtk::Orientation::VERTICAL, 4),
      hbox_buttons(Gtk::Orientation::HORIZONTAL, 4),
      header_remove_app_label("Remove Application shortcut(s)"),
      header_remove_description_label("Select one or more shortcuts you want to remove,\n then press the \"Remove selected\" button."),
      select_all_button("Select all"),
      unselect_all_button("Unselect all"),
      remove_selected_button("Remove selected"),
      cancel_button("Cancel"),
      active_bottle_(nullptr)
{
  set_transient_for(parent);
  set_title("Remove Application shortcut(s)");
  set_default_size(400, 450);
  set_modal(true);
  Pango::FontDescription fd_label;
  fd_label.set_size(12 * PANGO_SCALE);
  fd_label.set_weight(Pango::Weight::BOLD);
  auto font_label = Pango::Attribute::create_attr_font_desc(fd_label);
  Pango::AttrList attr_list_header_label;
  attr_list_header_label.insert(font_label);
  header_remove_app_label.set_attributes(attr_list_header_label);
  header_remove_app_label.set_margin_top(5);
  header_remove_app_label.set_margin_bottom(5);

  app_list_box.set_margin_top(5);
  app_list_box.set_margin_end(5);
  app_list_box.set_margin_bottom(6);
  app_list_box.set_margin_start(6);
  app_list_box.set_can_focus(true);
  app_list_box.set_selection_mode(Gtk::SelectionMode::MULTIPLE);
  app_list_box.set_vexpand(true);
  app_list_box.set_hexpand(true);
  app_list_box.set_halign(Gtk::Align::FILL);

  select_all_button.set_margin_start(5);
  select_all_button.set_margin_end(5);
  app_list_box.set_halign(Gtk::Align::FILL);
  unselect_all_button.set_margin_start(5);
  unselect_all_button.set_margin_end(5);
  app_list_box.set_halign(Gtk::Align::FILL);

  hbox_buttons.set_halign(Gtk::Align::END);
  hbox_buttons.set_margin(6);
  hbox_buttons.append(remove_selected_button);
  hbox_buttons.append(cancel_button);

  vbox.append(header_remove_app_label);
  vbox.append(header_remove_description_label);
  auto scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
  scroll->set_child(app_list_box);
  scroll->set_vexpand(true);
  vbox.append(*scroll);
  vbox.append(select_all_button);
  vbox.append(unselect_all_button);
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
      std::string label_name = (!app_data.description.empty()) ? app_data.name + " - " + app_data.description : app_data.name;
      Gtk::Label* label = Gtk::manage(new Gtk::Label(label_name));
      displayed_ids.push_back(app_data.id);
      app_list_box.append(*label);
    }
  }
  if (displayed_ids.empty())
    return;
  header_remove_app_label.set_text("Remove shortcuts from " + active_bottle_->name() + "?");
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
        Gtk::MessageDialog dialog(*this, "Error occurred during saving bottle config file.", false, Gtk::MessageType::ERROR, Gtk::ButtonsType::OK);
        dialog.set_title("An error has occurred!");
        dialog.set_modal(true);
        dialog.present();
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
      Gtk::MessageDialog dialog(*this, "You have not selected anything to remove. Select one or more shortcuts or press the cancel button.", false,
                                Gtk::MessageType::WARNING, Gtk::ButtonsType::OK);
      dialog.set_title("Nothing selected?");
      dialog.set_modal(true);
      dialog.present();
    }
  }
  else
  {
    Gtk::MessageDialog dialog(*this, "Error occurred during saving, because there is no active Windows machine set.", false, Gtk::MessageType::ERROR,
                              Gtk::ButtonsType::OK);
    dialog.set_title("Error during remove application saving");
    dialog.set_modal(true);
    dialog.present();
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
