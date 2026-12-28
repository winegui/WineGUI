/**
 * Copyright (c) 2020-2025 WineGUI
 *
 * \file    bottle_edit_window.cc
 * \brief   Wine bottle edit window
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
#include "bottle_edit_window.h"
#include "bottle_config_file.h"
#include "bottle_item.h"
#include "helper.h"
#include "machine_form.h"
#include "window_keys.h"
#include "wine_defaults.h"
#include "wine_runner_manager.h"
#include <optional>
#include <string_view>

/**
 * \brief Constructor
 * \param parent Reference to parent GTK Window
 */
BottleEditWindow::BottleEditWindow(Gtk::Window& parent)
    : vbox(Gtk::Orientation::VERTICAL, 12),
      hbox_buttons(Gtk::Orientation::HORIZONTAL, 8),
      name_label("Name: "),
      folder_name_label("Folder Name: "),
      wine_runner_label("Wine Runner: "),
      wine_bin_path_label("Wine Binary Path: "),
      windows_version_label("Windows Version: "),
      audio_driver_label("Audio Driver:"),
      virtual_desktop_resolution_label("Window Resolution:"),
      log_level_label("Log Level:"),
      description_label("Description:"),
      environment_variables_label("Environment Variables:"),
      hud_label("Performance Overlay:"),
      virtual_desktop_check("Enable Virtual Desktop Window"),
      enable_logging_check("Enable debug logging"),
      use_wine64_check("Prefer the wine64 binary instead of wine"),
      cpu_core_limit_label("CPU Core Limit:"),
      cpu_core_limit_check("Limit CPU cores"),
      hbox_cpu_core_limit(Gtk::Orientation::HORIZONTAL, 8),
      hbox_hud_checks(Gtk::Orientation::HORIZONTAL, 12),
      dxvk_hud_check("DXVK HUD"),
      gallium_hud_check("Gallium HUD"),
      mangohud_check("MangoHud"),
      configure_environment_variables_button("Configure Environment Variables"),
      manage_runners_button("Manage"),
      wine_bin_path_button("Select Folder…"),
      save_button("Save"),
      cancel_button("Cancel"),
      delete_button("Delete Machine"),
      busy_dialog(*this),
      active_bottle_(nullptr)
{
  set_transient_for(parent);
  set_default_size(600, 540);
  set_modal(true);
  WindowKeys::close_on_escape(*this);

  create_layout();

  // Signals
  wine_bin_path_button.signal_clicked().connect(sigc::mem_fun(*this, &BottleEditWindow::on_select_wine_bin_path));
  configure_environment_variables_button.signal_clicked().connect(
      [this]()
      {
        if (check_target())
          configure_environment_variables.emit();
      });
  delete_button.signal_clicked().connect(
      [this]()
      {
        if (check_target())
          remove_bottle.emit(this);
      });
  manage_runners_button.signal_clicked().connect(sigc::bind(manage_runners, this));
  wine_runner_combobox.signal_changed().connect(sigc::mem_fun(*this, &BottleEditWindow::on_wine_runner_changed));
  virtual_desktop_check.signal_toggled().connect(sigc::mem_fun(*this, &BottleEditWindow::on_virtual_desktop_toggle));
  enable_logging_check.signal_toggled().connect(sigc::mem_fun(*this, &BottleEditWindow::on_debug_logging_toggle));
  cpu_core_limit_check.signal_toggled().connect(sigc::mem_fun(*this, &BottleEditWindow::on_cpu_core_limit_toggle));
  cancel_button.signal_clicked().connect(sigc::mem_fun(*this, &BottleEditWindow::on_cancel_button_clicked));
  save_button.signal_clicked().connect(sigc::mem_fun(*this, &BottleEditWindow::on_save_button_clicked));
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
BottleEditWindow::~BottleEditWindow()
{
}

void BottleEditWindow::create_layout()
{
  vbox.set_margin(12);
  tabs.set_vexpand(true);
  for (auto* grid : {&general_grid, &performance_grid, &advanced_grid})
  {
    grid->set_margin(12);
    grid->set_column_spacing(12);
    grid->set_row_spacing(8);
  }

  name_label.set_halign(Gtk::Align::END);
  folder_name_label.set_halign(Gtk::Align::END);
  wine_runner_label.set_halign(Gtk::Align::END);
  wine_bin_path_label.set_halign(Gtk::Align::END);
  windows_version_label.set_halign(Gtk::Align::END);
  audio_driver_label.set_halign(Gtk::Align::END);
  virtual_desktop_resolution_label.set_halign(Gtk::Align::END);
  log_level_label.set_halign(Gtk::Align::END);
  environment_variables_label.set_halign(Gtk::Align::END);
  hud_label.set_halign(Gtk::Align::END);
  cpu_core_limit_label.set_halign(Gtk::Align::END);
  description_label.set_halign(Gtk::Align::END);
  description_label.set_valign(Gtk::Align::START);
  name_label.set_tooltip_text("Change the machine name");
  folder_name_label.set_tooltip_text("Change the machine folder; WineGUI-managed shortcuts will be refreshed automatically");
  wine_runner_label.set_tooltip_text("Select the Wine build used by this machine (system Wine, a downloaded Wine runner or a custom path)");
  wine_bin_path_label.set_tooltip_text("Change the path to the 'wine' binary for this machine");
  windows_version_label.set_tooltip_text("Change the Windows version");
  audio_driver_label.set_tooltip_text("Change the audio driver");
  virtual_desktop_resolution_label.set_tooltip_text("Set the emulated desktop resolution");
  log_level_label.set_tooltip_text("Change the Wine debug messages for logging");
  environment_variables_label.set_tooltip_text("Set one or more environment variables");
  hud_label.set_tooltip_text("Show a performance overlay (HUD) on top of your apps/games");
  cpu_core_limit_label.set_tooltip_text("Restrict Wine and its runner to a maximum number of permitted logical CPUs");
  description_label.set_tooltip_text("Add an additional description text to your machine");
  dxvk_hud_check.set_tooltip_text("Enable the DXVK HUD, showing device info and FPS (sets the DXVK_HUD environment variable).\nOnly for Direct3D "
                                  "applications running via DXVK.");
  gallium_hud_check.set_tooltip_text(
      "Enable the Mesa Gallium HUD, showing FPS, GPU load, VRAM usage and draw calls (sets the GALLIUM_HUD environment "
      "variable).\nOnly for OpenGL applications using a Mesa Gallium driver.");
  mangohud_check.set_tooltip_text(
      "Enable the MangoHud overlay for Vulkan & OpenGL (sets the MANGOHUD environment variable).\nRequires MangoHud to be "
      "installed on your system.");

  // Fill-in Audio drivers in combobox
  for (int i = BottleTypes::AudioDriverStart; i < BottleTypes::AudioDriverEnd; i++)
  {
    audio_driver_combobox.append(std::to_string(i), BottleTypes::to_string(BottleTypes::AudioDriver(i)));
  }
  virtual_desktop_check.set_active(false);
  enable_logging_check.set_active(false);

  log_level_combobox.append("0", "Off");
  log_level_combobox.append("1", "Error + Fixme (Default)");
  log_level_combobox.append("2", "Only Errors (Could improve performance)");
  log_level_combobox.append("3", "Also log warnings (recommended for debugging)");
  log_level_combobox.append("4", BottleTypes::debug_log_level_to_string(4));
  log_level_combobox.append("5", "Disable D3D/GL messages (could improve performance)");
  log_level_combobox.append("6", "Relay + Heap");
  log_level_combobox.append("7", "Relay + Message box");
  log_level_combobox.append("8", "All Except relay (too verbose)");
  log_level_combobox.append("9", "All (most likely too verbose)");
  log_level_combobox.set_tooltip_text("More info: https://wiki.winehq.org/Debug_Channels");
  for (auto* entry : {&name_entry, &folder_name_entry, &wine_bin_path_entry, &virtual_desktop_resolution_entry})
    entry->set_activates_default(true);
  name_entry.set_hexpand(true);
  folder_name_entry.set_hexpand(true);
  wine_bin_path_entry.set_hexpand(true);
  MachineForm::configure_runner(wine_runner_combobox);
  wine_runner_combobox.set_hexpand(true);
  manage_runners_button.set_tooltip_text("Download & manage Wine runners");
  windows_version_combobox.set_hexpand(true);
  audio_driver_combobox.set_hexpand(true);
  log_level_combobox.set_hexpand(true);
  description_text_view.set_hexpand(true);
  virtual_desktop_check.set_tooltip_text("Run applications inside a virtual desktop");
  enable_logging_check.set_tooltip_text("Enable output logging to disk");
  use_wine64_check.set_tooltip_text("Prefer wine64 when available. Otherwise, use wine.\n"
                                    "A 64-bit machine can run 32-bit applications if its Wine runner supports WoW64.");
  int available_cpu_count = 1;
  try
  {
    available_cpu_count = static_cast<int>(Helper::get_allowed_cpu_ids().size());
  }
  catch (const std::runtime_error&)
  {
  }
  cpu_core_limit_spin.set_range(1, std::max(1, available_cpu_count));
  cpu_core_limit_spin.set_increments(1, 1);
  cpu_core_limit_spin.set_value(std::max(1, available_cpu_count));
  cpu_core_limit_spin.set_numeric(true);
  cpu_core_limit_spin.set_width_chars(4);
  hbox_cpu_core_limit.append(cpu_core_limit_check);
  hbox_cpu_core_limit.append(cpu_core_limit_spin);
  folder_name_entry.set_tooltip_text("WineGUI-managed shortcuts will be refreshed after the folder is renamed.");

  MachineForm::configure_description(description_text_view);
  description_scrolled_window.set_has_frame(true);
  description_scrolled_window.set_child(description_text_view);
  description_scrolled_window.set_hexpand(true);
  description_scrolled_window.set_vexpand(true);

  int row = 0;
  general_grid.attach(name_label, 0, row);
  general_grid.attach(name_entry, 1, row++, 2);
  general_grid.attach(folder_name_label, 0, row);
  general_grid.attach(folder_name_entry, 1, row++, 2);
  general_grid.attach(wine_runner_label, 0, row);
  general_grid.attach(wine_runner_combobox, 1, row);
  general_grid.attach(manage_runners_button, 2, row++);
  general_grid.attach(wine_bin_path_label, 0, row);
  general_grid.attach(wine_bin_path_entry, 1, row);
  general_grid.attach(wine_bin_path_button, 2, row++);
  general_grid.attach(windows_version_label, 0, row);
  general_grid.attach(windows_version_combobox, 1, row++, 2);
  general_grid.attach(audio_driver_label, 0, row);
  general_grid.attach(audio_driver_combobox, 1, row++, 2);
  general_grid.attach(virtual_desktop_check, 1, row++, 2);
  general_grid.attach(virtual_desktop_resolution_label, 0, row);
  general_grid.attach(virtual_desktop_resolution_entry, 1, row++, 2);

  auto* icon_label = Gtk::make_managed<Gtk::Label>("Machine Icon:");
  icon_label->set_halign(Gtk::Align::END);
  auto* icon_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
  icon_preview_.set_pixel_size(40);
  auto* choose = Gtk::make_managed<Gtk::Button>("Choose Icon…");
  choose->set_valign(Gtk::Align::CENTER);
  reset_icon_.set_valign(Gtk::Align::CENTER);
  reset_icon_.set_tooltip_text("Use the Windows version logo");
  icon_row->append(icon_preview_);
  icon_row->append(*choose);
  icon_row->append(reset_icon_);
  general_grid.attach(*icon_label, 0, row);
  general_grid.attach(*icon_row, 1, row++, 2);
  choose->signal_clicked().connect(sigc::mem_fun(*this, &BottleEditWindow::choose_icon));
  reset_icon_.signal_clicked().connect(
      [this]
      {
        icon_change_ = std::string{};
        reset_icon_.set_sensitive(false);
        preview_windows_icon();
      });
  windows_version_combobox.signal_changed().connect(sigc::mem_fun(*this, &BottleEditWindow::preview_windows_icon));

  general_grid.attach(description_label, 0, row);
  general_grid.attach(description_scrolled_window, 1, row, 2);

  hbox_hud_checks.append(dxvk_hud_check);
  hbox_hud_checks.append(gallium_hud_check);
  hbox_hud_checks.append(mangohud_check);
  performance_grid.attach(hud_label, 0, 0);
  performance_grid.attach(hbox_hud_checks, 1, 0);
  performance_grid.attach(cpu_core_limit_label, 0, 1);
  performance_grid.attach(hbox_cpu_core_limit, 1, 1);

  advanced_grid.attach(enable_logging_check, 1, 0);
  advanced_grid.attach(log_level_label, 0, 1);
  advanced_grid.attach(log_level_combobox, 1, 1);
  advanced_grid.attach(environment_variables_label, 0, 2);
  advanced_grid.attach(configure_environment_variables_button, 1, 2);
  advanced_grid.attach(use_wine64_check, 1, 3);

  tabs.append_page(general_grid, "General");
  tabs.append_page(performance_grid, "Performance");
  tabs.append_page(advanced_grid, "Advanced");

  delete_button.set_halign(Gtk::Align::START);
  delete_button.set_hexpand(true);
  hbox_buttons.append(delete_button);
  save_button.add_css_class("suggested-action");
  hbox_buttons.append(cancel_button);
  hbox_buttons.append(save_button);

  target_notice_.set_wrap(true);
  target_notice_.set_xalign(0);
  target_notice_.add_css_class("error");
  target_notice_.set_visible(false);
  vbox.append(target_notice_);
  vbox.append(tabs);
  vbox.append(hbox_buttons);
  set_child(vbox);
  set_default_widget(save_button);

  // Fill the wine runner combobox (with at least: System Wine & Custom path)
  refresh_wine_runner_list();

  on_wine_runner_changed();
  virtual_desktop_resolution_sensitive(false);
  log_level_sensitive(false);
  cpu_core_limit_sensitive(false);
}

/**
 * \brief Same as show() but will also update the Window title, set name,
 * update list of windows versions, set active windows, audio driver and virtual desktop
 */
void BottleEditWindow::show()
{
  if (get_visible())
  {
    present();
    return;
  }
  if (active_bottle_ != nullptr)
  {
    edit_target_ = active_bottle_->identity();
    saving_ = false;
    update_target_actions();
    set_title("Edit Machine - " +
              ((!active_bottle_->name().empty()) ? active_bottle_->name() : active_bottle_->folder_name())); // Fallback to folder name

    icon_change_.reset();
    active_bottle_->set_logo(icon_preview_);
    std::error_code error;
    reset_icon_.set_sensitive(std::filesystem::is_regular_file(std::filesystem::symlink_status(MachineIcon::path(edit_target_.prefix), error)));

    // Set name
    name_entry.set_text(active_bottle_->name());
    // Set folder name
    folder_name_entry.set_text(active_bottle_->folder_name());
    // Set description
    description_text_view.get_buffer()->set_text(active_bottle_->description());

    // Set wine runner selection & binary path (refresh the runner list first, it may have changed)
    refresh_wine_runner_list();
    Glib::ustring wine_bin_path = active_bottle_->wine_bin_path();
    wine_bin_path_entry.set_text(wine_bin_path);
    if (wine_bin_path.empty())
    {
      wine_runner_combobox.set_active_id("system");
    }
    else if (std::optional<WineRunner::InstalledRunner> runner = WineRunnerManager::find_runner_by_bin_dir(wine_bin_path))
    {
      if (active_bottle_->bit() == BottleTypes::Bit::win32 && !runner->supports_win32)
      {
        wine_runner_combobox.set_active_id("system");
        wine_bin_path_entry.set_text("");
      }
      else
      {
        wine_runner_combobox.set_active_id(runner->bin_dir);
      }
    }
    else
    {
      wine_runner_combobox.set_active_id("custom");
    }

    // Clear list
    windows_version_combobox.remove_all();
    // Fill-in Windows versions in combobox
    for (std::vector<BottleTypes::WindowsAndBit>::iterator it = BottleTypes::SupportedWindowsVersions.begin();
         it != BottleTypes::SupportedWindowsVersions.end(); ++it)
    {
      // Only show the same bitness Windows versions
      if (active_bottle_->bit() == (*it).second)
      {
        auto index = std::distance(BottleTypes::SupportedWindowsVersions.begin(), it);
        windows_version_combobox.append(std::to_string(index),
                                        BottleTypes::to_string((*it).first) + " (" + BottleTypes::to_string((*it).second) + ')');
      }
    }
    windows_version_combobox.set_active_text(BottleTypes::to_string(active_bottle_->windows()) + " (" +
                                             BottleTypes::to_string(active_bottle_->bit()) + ")");
    audio_driver_combobox.set_active_id(std::to_string((int)active_bottle_->audio_driver()));
    const auto& resolution = active_bottle_->virtual_desktop();
    virtual_desktop_resolution_entry.set_text(resolution.empty() ? MachineForm::default_resolution : resolution);
    virtual_desktop_check.set_active(!resolution.empty());

    enable_logging_check.set_active(active_bottle_->is_debug_logging());
    log_level_combobox.set_active_id(std::to_string((int)active_bottle_->debug_log_level()));
    use_wine64_check.set_active(active_bottle_->use_wine64());
    int available_cpu_count = 1;
    try
    {
      available_cpu_count = static_cast<int>(Helper::get_allowed_cpu_ids().size());
    }
    catch (const std::runtime_error&)
    {
    }
    const int saved_cpu_core_limit = active_bottle_->cpu_core_limit();
    cpu_core_limit_spin.set_range(1, std::max({1, available_cpu_count, saved_cpu_core_limit}));
    cpu_core_limit_spin.set_value(saved_cpu_core_limit > 0 ? saved_cpu_core_limit : std::max(1, available_cpu_count));
    cpu_core_limit_check.set_active(saved_cpu_core_limit > 0);
    sync_hud_controls(active_bottle_->env_vars(), false);
  }
  else
    return;
  tabs.set_current_page(0);
  name_entry.grab_focus();
  present();
}

void BottleEditWindow::sync_hud_controls(const std::vector<std::pair<std::string, std::string>>& variables, bool changed_only)
{
  if (!active_bottle_)
    return;

  // A nested Environment Variables save should leave unrelated unsaved toggles alone.
  auto value_of = [](const auto& vars, std::string_view key) -> std::optional<std::string_view>
  {
    for (const auto& [name, value] : vars)
      if (name == key)
        return value;
    return std::nullopt;
  };
  auto sync = [&](Gtk::CheckButton& check, std::string_view key)
  {
    const auto saved = value_of(variables, key);
    if (!changed_only || saved != value_of(active_bottle_->env_vars(), key))
      check.set_active(saved.has_value());
  };
  sync(dxvk_hud_check, "DXVK_HUD");
  sync(gallium_hud_check, "GALLIUM_HUD");
  sync(mangohud_check, "MANGOHUD");
}

/**
 * \brief Signal handler when a new bottle is set in the main window
 * \param[in] bottle - New bottle
 */
void BottleEditWindow::set_active_bottle(BottleItem* bottle)
{
  active_bottle_ = bottle;
  if (get_visible())
    update_target_actions();
}

void BottleEditWindow::update_target_actions()
{
  const bool available = active_bottle_ && !edit_target_.machine_id.empty() && active_bottle_->identity() == edit_target_;
  target_notice_.set_visible(!available);
  save_button.set_sensitive(available && !saving_);
  delete_button.set_sensitive(available && !saving_);
  configure_environment_variables_button.set_sensitive(available && !saving_);
}

bool BottleEditWindow::check_target()
{
  if (saving_)
    return false;
  if (active_bottle_ && active_bottle_->identity() == edit_target_ && BottleConfigFile::matches_machine(edit_target_))
    return true;
  error_dialog_.show_message("The original machine is no longer available. Refresh and reopen Edit Machine.");
  return false;
}

/**
 * \brief Signal handler for resetting the active bottle to null
 */
void BottleEditWindow::reset_active_bottle()
{
  set_active_bottle(nullptr);
}

/**
 * \brief Triggered when bottle is actually confirmed to be removed
 */
void BottleEditWindow::bottle_removed()
{
  set_visible(false); // Hide the edit window
}

/**
 * \brief (Re)fill the wine runner combobox with: System Wine, the installed Wine runners & Custom path.
 * Keeps the current selection when possible. Also called when the set of installed runners changed.
 */
void BottleEditWindow::refresh_wine_runner_list()
{
  Glib::ustring previous_selection = wine_runner_combobox.get_active_id();
  wine_runner_combobox.remove_all();
  wine_runner_combobox.append("system", "System Wine (default)");
  for (const WineRunner::InstalledRunner& runner : WineRunnerManager::get_installed_runners())
  {
    if (active_bottle_ != nullptr && active_bottle_->bit() == BottleTypes::Bit::win32 && !runner.supports_win32)
      continue;
    Glib::ustring text = runner.display_name;
    if (!runner.wine_version.empty())
      text += " — Wine " + runner.wine_version;
    // The absolute wine binary directory doubles as unique combobox ID (it can never collide with "system"/"custom")
    wine_runner_combobox.append(runner.bin_dir, text);
  }
  wine_runner_combobox.append("custom", "Custom path");
  if (previous_selection.empty())
  {
    wine_runner_combobox.set_active_id("system");
  }
  else if (!wine_runner_combobox.set_active_id(previous_selection))
  {
    // The previously selected runner was removed, fall back to a custom path (keeping the path as text)
    wine_bin_path_entry.set_text(previous_selection);
    wine_runner_combobox.set_active_id("custom");
  }
}

/**
 * \brief Handler when the bottle is updated.
 */
void BottleEditWindow::on_bottle_updated()
{
  busy_dialog.hide();
  set_visible(false); // Hide the edit Window
}

void BottleEditWindow::set_custom_path_visible(bool visible)
{
  wine_bin_path_label.set_visible(visible);
  wine_bin_path_entry.set_visible(visible);
  wine_bin_path_button.set_visible(visible);
}

/**
 * \brief Enable/disable desktop resolution fields.
 * \param sensitive Set true to enable, false for disable
 */
void BottleEditWindow::virtual_desktop_resolution_sensitive(bool sensitive)
{
  virtual_desktop_resolution_label.set_sensitive(sensitive);
  virtual_desktop_resolution_entry.set_sensitive(sensitive);
}

/**
 * \brief Enable/disable debug log level
 * \param sensitive Set true to enable, false for disable
 */
void BottleEditWindow::log_level_sensitive(bool sensitive)
{
  log_level_label.set_sensitive(sensitive);
  log_level_combobox.set_sensitive(sensitive);
}

/**
 * \brief Signal handler when the virtual desktop checkbox is checked.
 * It will show the additional resolution input field.
 */
void BottleEditWindow::on_virtual_desktop_toggle()
{
  virtual_desktop_resolution_sensitive(virtual_desktop_check.get_active());
}

/**
 * \brief Signal handler when the debug logging checkbox is checked.
 * It will show the additional log level input field.
 */
void BottleEditWindow::on_debug_logging_toggle()
{
  log_level_sensitive(enable_logging_check.get_active());
}

void BottleEditWindow::cpu_core_limit_sensitive(bool sensitive)
{
  cpu_core_limit_spin.set_sensitive(sensitive);
}

void BottleEditWindow::on_cpu_core_limit_toggle()
{
  cpu_core_limit_sensitive(cpu_core_limit_check.get_active());
}

/**
 * \brief Signal handler when the Wine runner selection changed.
 * The 'Wine Binary Path' text and button widgets are only visible for the 'Custom path' option.
 */
void BottleEditWindow::on_wine_runner_changed()
{
  set_custom_path_visible(wine_runner_combobox.get_active_id() == "custom");
}

/**
 * \brief Triggered when select folder button (next to 'Wine Binary Path') is clicked.
 */
void BottleEditWindow::on_select_wine_bin_path()
{
  auto dialog = Gtk::FileDialog::create();
  dialog->set_title("Choose a folder");
  dialog->set_modal(true);
  {
    auto folder = Gio::File::create_for_path(wine_bin_path_entry.get_text());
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
                            wine_bin_path_entry.set_text(folder->get_path());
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
void BottleEditWindow::on_cancel_button_clicked()
{
  set_visible(false);
}

/**
 * \brief Triggered when save button is clicked
 */
void BottleEditWindow::on_save_button_clicked()
{
  if (!active_bottle_ || !check_target())
    return;
  const auto runner = wine_runner_combobox.get_active_id();
  Glib::ustring wine_path;
  if (runner == "custom")
  {
    wine_path = wine_bin_path_entry.get_text();
    if (wine_path.find_first_not_of(" \t\n\r") == Glib::ustring::npos)
    {
      tabs.set_current_page(0);
      wine_bin_path_entry.grab_focus();
      error_dialog_.show_message("Choose the folder containing the Wine binary or select System Wine.");
      return;
    }
  }
  else if (runner != "system")
  {
    wine_path = runner;
  }

  if (active_bottle_->bit() == BottleTypes::Bit::win32 && !wine_path.empty() && Helper::is_geproton_runner(wine_path))
  {
    tabs.set_current_page(0);
    wine_runner_combobox.grab_focus();
    error_dialog_.show_message("GE-Proton requires a 64-bit machine. Select System Wine or a runner that supports 32-bit machines.");
    return;
  }

  // First disable save button (avoid multiple presses)
  saving_ = true;
  update_target_actions();

  std::string::size_type sz;

  UpdateBottleStruct update_bottle_struct;
  update_bottle_struct.target = edit_target_;
  update_bottle_struct.icon = icon_change_;
  update_bottle_struct.windows_version = WineDefaults::WindowsOs; // Fallback
  update_bottle_struct.audio = WineDefaults::AudioDriver;         // Fallback
  update_bottle_struct.virtual_desktop_resolution = "";           // Empty string default (= disabled windowed mode)
  update_bottle_struct.wine_bin_path = wine_path;
  update_bottle_struct.debug_log_level = 1; // Default Wine debug level

  update_bottle_struct.name = name_entry.get_text();
  update_bottle_struct.folder_name = folder_name_entry.get_text();
  update_bottle_struct.description = description_text_view.get_buffer()->get_text();
  bool is_desktop_enabled = virtual_desktop_check.get_active();
  if (is_desktop_enabled)
  {
    update_bottle_struct.virtual_desktop_resolution = virtual_desktop_resolution_entry.get_text();
  }
  update_bottle_struct.is_debug_logging = enable_logging_check.get_active();
  update_bottle_struct.enable_dxvk_hud = dxvk_hud_check.get_active();
  update_bottle_struct.enable_gallium_hud = gallium_hud_check.get_active();
  update_bottle_struct.enable_mangohud = mangohud_check.get_active();
  update_bottle_struct.use_wine64 = use_wine64_check.get_active();
  update_bottle_struct.cpu_core_limit = cpu_core_limit_check.get_active() ? static_cast<int>(cpu_core_limit_spin.get_value_as_int()) : 0;
  try
  {
    update_bottle_struct.debug_log_level = std::stoi(log_level_combobox.get_active_id(), &sz);
  }
  catch (const std::runtime_error& error)
  {
  }
  catch (const std::invalid_argument& e)
  {
  }
  catch (const std::out_of_range& e)
  {
  }
  // Ignore the catches
  try
  {
    size_t win_bit_index = size_t(std::stoi(windows_version_combobox.get_active_id(), &sz));
    const auto& [currentWindowsVersionName, _] = BottleTypes::SupportedWindowsVersions.at(win_bit_index);
    update_bottle_struct.windows_version = currentWindowsVersionName;
  }
  catch (const std::runtime_error& error)
  {
  }
  catch (const std::invalid_argument& e)
  {
  }
  catch (const std::out_of_range& e)
  {
  }
  // Ignore the catches
  try
  {
    size_t audio_index = size_t(std::stoi(audio_driver_combobox.get_active_id(), &sz));
    update_bottle_struct.audio = BottleTypes::AudioDriver(audio_index);
  }
  catch (const std::runtime_error& error)
  {
  }
  catch (const std::invalid_argument& e)
  {
  }
  catch (const std::out_of_range& e)
  {
  }
  // Ignore the catches

  const bool prefix_mutation_requested =
      (active_bottle_->windows() != update_bottle_struct.windows_version ||
       active_bottle_->virtual_desktop() != update_bottle_struct.virtual_desktop_resolution ||
       active_bottle_->audio_driver() != update_bottle_struct.audio || active_bottle_->folder_name() != update_bottle_struct.folder_name);
  if (prefix_mutation_requested)
  {
    busy_dialog.set_message("Updating Windows Machine", "Busy applying all your changes currently.");
    busy_dialog.present();
  }

  update_bottle.emit(update_bottle_struct);
}

void BottleEditWindow::preview_windows_icon()
{
  if ((icon_change_ && !icon_change_->empty()) || (!icon_change_ && active_bottle_ && active_bottle_->has_custom_logo()))
    return;
  const auto id = windows_version_combobox.get_active_id();
  if (!id.empty())
    icon_preview_.set(BottleItem::windows_logo(BottleTypes::SupportedWindowsVersions.at(std::stoul(id.raw())).first));
}

void BottleEditWindow::choose_icon()
{
  if (!check_target())
    return;
  auto dialog = Gtk::FileDialog::create();
  dialog->set_title("Choose Machine Icon");
  auto filter = Gtk::FileFilter::create();
  filter->set_name("Images (PNG, SVG, JPEG, ICO)");
  for (const auto* suffix : {"png", "svg", "jpg", "jpeg", "ico"})
    filter->add_suffix(suffix);
  auto filters = Gio::ListStore<Gtk::FileFilter>::create();
  filters->append(filter);
  dialog->set_filters(filters);
  dialog->set_default_filter(filter);
  dialog->open(*this,
               [this, dialog, target = edit_target_](const Glib::RefPtr<Gio::AsyncResult>& result)
               {
                 if (!get_visible() || target != edit_target_ || !check_target())
                   return;
                 try
                 {
                   const auto file = dialog->open_finish(result);
                   const auto pixbuf = Gdk::Pixbuf::create_from_file(file->get_path(), MachineIcon::max_dimension, MachineIcon::max_dimension, true);
                   auto texture = Gdk::Texture::create_for_pixbuf(pixbuf);
                   auto png = texture->save_to_png_bytes();
                   gsize size = 0;
                   const auto* data = static_cast<const char*>(png->get_data(size));
                   icon_change_ = std::string(data, size);
                   icon_preview_.set(texture);
                   reset_icon_.set_sensitive(true);
                 }
                 catch (const Gtk::DialogError&)
                 {
                   // The chooser was dismissed.
                 }
                 catch (const Glib::Error& error)
                 {
                   error_dialog_.show_message(Glib::ustring("Could not load the machine icon.\n\n") + error.what());
                 }
               });
}
