/**
 * Copyright (c) 2019-2025 WineGUI
 *
 * \file    preferences_window.cc
 * \brief   Application preferences GTK4 window class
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
#include "preferences_window.h"
#include "general_config_file.h"
#include "helper.h"
#include "window_keys.h"

namespace
{
  AdwPreferencesGroup* add_group(Gtk::Box& parent, const char* title)
  {
    auto group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(group, title);
    gtk_box_append(parent.gobj(), GTK_WIDGET(group));
    return group;
  }

  AdwSwitchRow* add_switch(AdwPreferencesGroup* group, const char* title, const char* subtitle)
  {
    auto row = ADW_SWITCH_ROW(adw_switch_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
    adw_preferences_group_add(group, GTK_WIDGET(row));
    return row;
  }
}

void PreferencesWindow::apply_color_scheme(ColorScheme scheme)
{
  auto style = ADW_COLOR_SCHEME_DEFAULT;
  if (scheme == ColorScheme::Light)
    style = ADW_COLOR_SCHEME_FORCE_LIGHT;
  else if (scheme == ColorScheme::Dark)
    style = ADW_COLOR_SCHEME_FORCE_DARK;
  adw_style_manager_set_color_scheme(adw_style_manager_get_default(), style);
}

void PreferencesWindow::add_color_scheme_row(AdwPreferencesGroup* group)
{
  auto row = ADW_ACTION_ROW(adw_action_row_new());
  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "Color scheme");
  auto buttons = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL);
  buttons->add_css_class("linked");
  buttons->set_valign(Gtk::Align::CENTER);
  light_button.set_group(system_button);
  dark_button.set_group(system_button);

  auto add = [this, buttons](Gtk::ToggleButton& button, ColorScheme scheme)
  {
    buttons->append(button);
    button.signal_toggled().connect(
        [this, &button, scheme]()
        {
          if (button.get_active())
          {
            selected_scheme_ = scheme;
            apply_color_scheme(scheme);
          }
        });
  };
  add(system_button, ColorScheme::System);
  add(light_button, ColorScheme::Light);
  add(dark_button, ColorScheme::Dark);
  adw_action_row_add_suffix(row, GTK_WIDGET(buttons->gobj()));
  adw_preferences_group_add(group, GTK_WIDGET(row));
}

PreferencesWindow::PreferencesWindow(Gtk::Window& parent)
    : vbox(Gtk::Orientation::VERTICAL),
      hbox_buttons(Gtk::Orientation::HORIZONTAL, 8),
      save_button("Save"),
      cancel_button("Cancel")
{
  set_transient_for(parent);
  set_title("WineGUI Preferences");
  set_default_size(580, -1);
  set_modal(true);
  WindowKeys::close_on_escape(*this);

  auto scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
  scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
  scroll->set_propagate_natural_height(true);
  scroll->set_vexpand(true);
  auto sections = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 24);
  sections->set_margin(20);
  sections->set_margin_bottom(6);
  scroll->set_child(*sections);
  vbox.append(*scroll);

  auto machines = add_group(*sections, "Machines");
  default_folder_entry = ADW_ENTRY_ROW(adw_entry_row_new());
  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(default_folder_entry), "Default storage location");
  select_folder_button.set_icon_name("folder-open-symbolic");
  select_folder_button.set_tooltip_text("Select a folder for Wine prefixes");
  select_folder_button.add_css_class("flat");
  select_folder_button.set_valign(Gtk::Align::CENTER);
  adw_entry_row_add_suffix(default_folder_entry, GTK_WIDGET(select_folder_button.gobj()));
  adw_preferences_group_add(machines, GTK_WIDGET(default_folder_entry));
  display_default_wine_machine_switch = add_switch(machines, "Default Wine machine", "Show the default Wine machine (~/.wine) in the list.");

  auto appearance = add_group(*sections, "Appearance");
  add_color_scheme_row(appearance);
  show_machine_header_switch = add_switch(appearance, "Show machine header", "Display the Windows icon and machine details beside the top buttons.");
  large_toolbar_buttons_switch = add_switch(appearance, "Large toolbar buttons", "Show larger icons above the labels in the top toolbar.");
  remember_recent_apps_switch = add_switch(appearance, "Recently launched", "Show and record recently launched applications for each machine.");

  auto general = add_group(*sections, "General");
  enable_logging_stderr_switch = add_switch(general, "Log standard error", "Include standard error in the log file when logging is enabled.");
  check_for_updates_switch = add_switch(general, "Check for updates", "Check automatically for updates during application startup.");

  hbox_buttons.set_halign(Gtk::Align::END);
  hbox_buttons.set_margin_top(10);
  hbox_buttons.set_margin_end(20);
  hbox_buttons.set_margin_bottom(14);
  save_button.add_css_class("suggested-action");
  hbox_buttons.append(cancel_button);
  hbox_buttons.append(save_button);
  vbox.append(hbox_buttons);
  set_child(vbox);
  set_default_widget(save_button);

  // Signals
  select_folder_button.signal_clicked().connect(sigc::mem_fun(*this, &PreferencesWindow::on_select_folder));
  cancel_button.signal_clicked().connect(sigc::mem_fun(*this, &PreferencesWindow::on_cancel_button_clicked));
  save_button.signal_clicked().connect(sigc::mem_fun(*this, &PreferencesWindow::on_save_button_clicked));
  // Hide window instead of destroy
  signal_close_request().connect(
      [this]() -> bool
      {
        on_cancel_button_clicked();
        return true; // stop default destroy
      },
      false);
}

/**
 * \brief Destructor
 */
PreferencesWindow::~PreferencesWindow()
{
}

/**
 * \brief Same as show() but will also load the WineGUI preferences from disk
 */
void PreferencesWindow::show()
{
  GeneralConfigData general_config = GeneralConfigFile::read_config_file();
  saved_scheme_ = general_config.color_scheme;
  selected_scheme_ = saved_scheme_;
  system_button.set_active(saved_scheme_ == ColorScheme::System);
  light_button.set_active(saved_scheme_ == ColorScheme::Light);
  dark_button.set_active(saved_scheme_ == ColorScheme::Dark);
  gtk_editable_set_text(GTK_EDITABLE(default_folder_entry), general_config.default_folder.c_str());
  adw_switch_row_set_active(display_default_wine_machine_switch, general_config.display_default_wine_machine);
  adw_switch_row_set_active(enable_logging_stderr_switch, general_config.enable_logging_stderr);
  adw_switch_row_set_active(check_for_updates_switch, general_config.check_for_updates_startup);
  adw_switch_row_set_active(show_machine_header_switch, general_config.show_machine_header);
  adw_switch_row_set_active(large_toolbar_buttons_switch, general_config.large_toolbar_buttons);
  adw_switch_row_set_active(remember_recent_apps_switch, general_config.remember_recent_apps);
  // Call parent present
  present();
}

/**
 * \brief Triggered when select folder button is clicked
 */
void PreferencesWindow::on_select_folder()
{
  auto dialog = Gtk::FileDialog::create();
  dialog->set_title("Choose a folder");
  dialog->set_modal(true);
  {
    // Grep the default gnome application configuration folder (like the .local/share/winegui)
    static const std::vector<std::string> wineGuiDataDirs{Glib::get_user_data_dir(), "winegui"};
    static const std::string WineGuiDataDir = Glib::build_path(G_DIR_SEPARATOR_S, wineGuiDataDirs);
    auto folder = Gio::File::create_for_path(WineGuiDataDir);
    if (!folder->get_path().empty())
    {
      dialog->set_initial_folder(folder);
    }
  }

  dialog->select_folder(*this,
                        [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result)
                        {
                          try
                          {
                            auto folder = dialog->select_folder_finish(result);
                            gtk_editable_set_text(GTK_EDITABLE(default_folder_entry), folder->get_path().c_str());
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
void PreferencesWindow::on_cancel_button_clicked()
{
  apply_color_scheme(saved_scheme_);
  set_visible(false);
}

/**
 * \brief Triggered when save button is clicked
 */
void PreferencesWindow::on_save_button_clicked()
{
  // Save preferences to disk
  GeneralConfigData general_config;
  general_config.default_folder = gtk_editable_get_text(GTK_EDITABLE(default_folder_entry));
  try
  {
    Helper::prepare_machine_storage(general_config.default_folder);
  }
  catch (const std::runtime_error& error)
  {
    error_dialog_.show_message(error.what());
    return;
  }

  general_config.display_default_wine_machine = adw_switch_row_get_active(display_default_wine_machine_switch);
  general_config.enable_logging_stderr = adw_switch_row_get_active(enable_logging_stderr_switch);
  general_config.check_for_updates_startup = adw_switch_row_get_active(check_for_updates_switch);
  general_config.color_scheme = selected_scheme_;
  general_config.show_machine_header = adw_switch_row_get_active(show_machine_header_switch);
  general_config.large_toolbar_buttons = adw_switch_row_get_active(large_toolbar_buttons_switch);
  general_config.remember_recent_apps = adw_switch_row_get_active(remember_recent_apps_switch);
  if (!GeneralConfigFile::write_config_file(general_config))
  {
    error_dialog_.show_message("Could not save your preferences. Check write access to the WineGUI configuration folder.");
  }
  else
  {
    // Hide preferences window
    set_visible(false);
    // Trigger manager update & UI update
    config_saved.emit();
  }
}
