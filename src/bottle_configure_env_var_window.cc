/**
 * Copyright (c) 2024-2025 WineGUI
 *
 * \file    bottle_configure_env_var_window.cc
 * \brief   Configure bottle environment variables GTK3 Window class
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
#include "bottle_configure_env_var_window.h"
#include "bottle_config_file.h"
#include "bottle_item.h"
#include "helper.h"
#include "window_keys.h"
#include <iostream>
#include <set>

/**
 * \brief Constructor
 * \param parent Reference to parent GTK Window
 */
BottleConfigureEnvVarWindow::BottleConfigureEnvVarWindow(Gtk::Window& parent)
    : vbox(Gtk::Orientation::VERTICAL, 12),
      hbox_buttons(Gtk::Orientation::HORIZONTAL, 8),
      add_button("Add"),
      remove_button("Remove"),
      save_button("Save"),
      cancel_button("Cancel"),
      shortcut_warning_(parent, DialogWindow::DialogType::WARNING),
      active_bottle_(nullptr)
{
  set_transient_for(parent);
  set_title("Configure Environment Variables");
  set_default_size(520, 360);
  set_modal(true);
  WindowKeys::close_on_escape(*this);

  vbox.set_margin(12);
  m_ScrolledWindow.set_child(m_ColumnView);
  m_ScrolledWindow.set_has_frame(true);
  m_ScrolledWindow.set_vexpand(true);
  vbox.append(m_ScrolledWindow);

  hbox_buttons.append(add_button);
  hbox_buttons.append(remove_button);
  cancel_button.set_hexpand(true);
  cancel_button.set_halign(Gtk::Align::END);
  save_button.add_css_class("suggested-action");
  hbox_buttons.append(cancel_button);
  hbox_buttons.append(save_button);
  vbox.append(hbox_buttons);
  set_child(vbox);
  set_default_widget(save_button);

  // Create list model
  env_var_store_ = Gio::ListStore<EnvVarModelRow>::create();
  // Set list model and selection model
  env_var_selection_model_ = Gtk::SingleSelection::create(env_var_store_);
  env_var_selection_model_->set_autoselect(false);
  env_var_selection_model_->set_can_unselect(true);
  m_ColumnView.set_model(env_var_selection_model_);
  remove_button.set_sensitive(false);
  env_var_selection_model_->property_selected().signal_changed().connect(
      [this] { remove_button.set_sensitive(env_var_selection_model_->get_selected() != GTK_INVALID_LIST_POSITION); });

  // Name column
  auto factory = Gtk::SignalListItemFactory::create();
  factory->signal_setup().connect(sigc::bind(sigc::mem_fun(*this, &BottleConfigureEnvVarWindow::on_setup_env_var_cell), true));
  factory->signal_bind().connect(sigc::mem_fun(*this, &BottleConfigureEnvVarWindow::bind_name_cell));
  auto column = Gtk::ColumnViewColumn::create("Name", factory);
  column->set_expand(true);
  m_ColumnView.append_column(column);

  // Value column
  factory = Gtk::SignalListItemFactory::create();
  factory->signal_setup().connect(sigc::bind(sigc::mem_fun(*this, &BottleConfigureEnvVarWindow::on_setup_env_var_cell), false));
  factory->signal_bind().connect(sigc::mem_fun(*this, &BottleConfigureEnvVarWindow::bind_value_cell));
  column = Gtk::ColumnViewColumn::create("Value", factory);
  column->set_expand(true);
  m_ColumnView.append_column(column);

  // Signals
  add_button.signal_clicked().connect(sigc::mem_fun(*this, &BottleConfigureEnvVarWindow::on_add_button_clicked));
  remove_button.signal_clicked().connect(sigc::mem_fun(*this, &BottleConfigureEnvVarWindow::on_remove_button_clicked));
  cancel_button.signal_clicked().connect(sigc::mem_fun(*this, &BottleConfigureEnvVarWindow::on_cancel_button_clicked));
  save_button.signal_clicked().connect(sigc::mem_fun(*this, &BottleConfigureEnvVarWindow::on_save_button_clicked));
  // On show signal, load the environment variables from the config file
  signal_show().connect(sigc::mem_fun(*this, &BottleConfigureEnvVarWindow::load_environment_variables_from_config));
  // Hide window instead of destroy
  signal_close_request().connect(
      [this]() -> bool
      {
        set_visible(false);
        return true; // stop default destroy
      },
      false);
}

void BottleConfigureEnvVarWindow::on_setup_env_var_cell(const Glib::RefPtr<Gtk::ListItem>& list_item, bool is_name)
{
  auto entry = Gtk::make_managed<Gtk::Entry>();
  entry->set_hexpand(true);

  // Ensure the row gets selected when the user interacts with the Entry.
  // Otherwise SingleSelection may remain unselected because the Entry consumes the click.
  {
    auto click = Gtk::GestureClick::create();
    click->signal_pressed().connect(
        [this, list_item](int /*n_press*/, double /*x*/, double /*y*/)
        {
          if (!env_var_selection_model_)
            return;
          const auto pos = list_item->get_position();
          if (pos != static_cast<guint>(-1))
            env_var_selection_model_->set_selected(pos);
        });
    entry->add_controller(click);

    auto focus = Gtk::EventControllerFocus::create();
    focus->signal_enter().connect(
        [this, list_item]()
        {
          if (!env_var_selection_model_)
            return;
          const auto pos = list_item->get_position();
          if (pos != static_cast<guint>(-1))
            env_var_selection_model_->set_selected(pos);
        });
    entry->add_controller(focus);
  }

  entry->signal_changed().connect(
      [list_item, entry, is_name]()
      {
        const auto item = list_item->get_item();
        const auto row = std::dynamic_pointer_cast<EnvVarModelRow>(item);
        if (!row)
          return;
        if (is_name)
        {
          row->name = entry->get_text();
        }
        else
        {
          row->value = entry->get_text();
        }
      });
  list_item->set_child(*entry);
}

void BottleConfigureEnvVarWindow::bind_name_cell(const Glib::RefPtr<Gtk::ListItem>& list_item)
{
  const auto item = list_item->get_item();
  const auto row = std::dynamic_pointer_cast<EnvVarModelRow>(item);
  auto* entry = dynamic_cast<Gtk::Entry*>(list_item->get_child());
  if (!entry)
    return;
  entry->set_text(row ? row->name : "");
}

void BottleConfigureEnvVarWindow::bind_value_cell(const Glib::RefPtr<Gtk::ListItem>& list_item)
{
  const auto item = list_item->get_item();
  const auto row = std::dynamic_pointer_cast<EnvVarModelRow>(item);
  auto* entry = dynamic_cast<Gtk::Entry*>(list_item->get_child());
  if (!entry)
    return;
  entry->set_text(row ? row->value : "");
}

/**
 * \brief Destructor
 */
BottleConfigureEnvVarWindow::~BottleConfigureEnvVarWindow()
{
}

/**
 * \brief Signal handler when a new bottle is set in the main window
 * \param[in] bottle Current active bottle
 */
void BottleConfigureEnvVarWindow::set_active_bottle(BottleItem* bottle)
{
  active_bottle_ = bottle;
}

/**
 * \brief Signal handler for resetting the active bottle to null
 */
void BottleConfigureEnvVarWindow::reset_active_bottle()
{
  active_bottle_ = nullptr;
}

void BottleConfigureEnvVarWindow::load_environment_variables_from_config()
{
  // Clear list model
  env_var_store_->remove_all();

  edit_target_ = active_bottle_ ? active_bottle_->identity() : MachineIdentity{};
  if (active_bottle_ != nullptr)
  {
    std::string prefix_path = active_bottle_->wine_location();
    BottleConfigData bottle_config;
    std::map<int, ApplicationData> app_list;
    std::tie(bottle_config, app_list) = BottleConfigFile::read_config_file(prefix_path);

    for (const auto& [name, value] : bottle_config.env_vars)
    {
      env_var_store_->append(EnvVarModelRow::create(name, value));
    }
  }
}

void BottleConfigureEnvVarWindow::on_add_button_clicked()
{
  env_var_store_->append(EnvVarModelRow::create("", ""));
  const auto pos = env_var_store_->get_n_items();
  if (pos > 0)
  {
    env_var_selection_model_->set_selected(pos - 1);
  }
}

void BottleConfigureEnvVarWindow::on_remove_button_clicked()
{
  const auto selected = env_var_selection_model_->get_selected();
  if (selected != static_cast<guint>(-1))
  {
    env_var_store_->remove(selected);
  }
}

/**
 * \brief Triggered when cancel button is clicked
 */
void BottleConfigureEnvVarWindow::on_cancel_button_clicked()
{
  set_visible(false);
}

/**
 * \brief Triggered when save button is clicked
 */
void BottleConfigureEnvVarWindow::on_save_button_clicked()
{
  if (active_bottle_ && active_bottle_->identity() == edit_target_ && BottleConfigFile::matches_machine(edit_target_))
  {
    const auto& prefix_path = edit_target_.prefix;
    // Read existing config data
    BottleConfigData bottle_config;
    std::map<int, ApplicationData> app_list;
    std::tie(bottle_config, app_list) = BottleConfigFile::read_config_file(prefix_path);

    if (!bottle_config.load_error.empty() || bottle_config.library.machine_id != edit_target_.machine_id)
    {
      error_dialog_.show_message("The machine changed. Reopen the environment variables before saving.");
      return;
    }

    // Only the Remove button deletes a row. Never drop incomplete edits on Save.
    std::set<std::string> names;
    bottle_config.env_vars.clear();
    const auto n_items = env_var_store_->get_n_items();
    for (guint i = 0; i < n_items; ++i)
    {
      const auto row = env_var_store_->get_item(i);
      if (row->name.find_first_not_of(" \t\r\n") == Glib::ustring::npos || row->value.empty())
      {
        env_var_selection_model_->set_selected(i);
        error_dialog_.show_message("Enter a name and a value for row " + std::to_string(i + 1) + ", or select Remove to delete it.");
        return;
      }
      if (!names.insert(row->name.raw()).second)
      {
        env_var_selection_model_->set_selected(i);
        error_dialog_.show_message("Row " + std::to_string(i + 1) + " repeats a variable name. Use each name only once.");
        return;
      }
      bottle_config.env_vars.emplace_back(row->name, row->value);
    }

    if (!BottleConfigFile::write_config_file(prefix_path, bottle_config, app_list))
    {
      error_dialog_.show_message("Could not save the environment variables.");
    }
    else
    {
      const auto stale_shortcuts = Helper::refresh_managed_shortcuts(active_bottle_->name(), prefix_path, bottle_config, app_list, prefix_path);
      set_visible(false);
      if (!stale_shortcuts.empty())
      {
        shortcut_warning_.show_message(
            "The environment variables were saved, but some shortcuts could not be refreshed. Recreate those shortcuts manually.");
      }

      // Trigger update config signal (so the bottle config file will be re-read)
      config_saved.emit(bottle_config);
    }
  }
  else
  {
    error_dialog_.show_message("The original machine is no longer available. No environment variables were saved.");
  }
}
