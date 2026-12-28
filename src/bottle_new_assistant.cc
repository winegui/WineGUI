/**
 * Copyright (c) 2019-2025 WineGUI
 *
 * \file    bottle_new_assistant.cc
 * \brief   New Wine bottle assistant (Wizard with steps)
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
#include "bottle_new_assistant.h"
#include "bottle_types.h"
#include "helper.h"
#include "machine_form.h"
#include "window_keys.h"
#include "wine_defaults.h"
#include "wine_runner_manager.h"
#include <algorithm>
#include <filesystem>

namespace
{
  Gtk::Label& wrapped_label(const Glib::ustring& text)
  {
    auto* label = Gtk::make_managed<Gtk::Label>(text);
    label->set_wrap(true);
    label->set_xalign(0);
    return *label;
  }

  Gtk::Grid& add_form(Gtk::Box& page, const Glib::ustring& title, const Glib::ustring& hint)
  {
    auto& heading = wrapped_label(title);
    heading.set_markup("<big><b>" + Glib::Markup::escape_text(title) + "</b></big>");
    page.append(heading);
    page.append(wrapped_label(hint));

    auto* grid = Gtk::make_managed<Gtk::Grid>();
    grid->set_margin_top(8);
    grid->set_column_spacing(12);
    grid->set_row_spacing(8);
    page.append(*grid);
    return *grid;
  }

  Gtk::Label& add_field(Gtk::Grid& page, int row, const Glib::ustring& text, Gtk::Widget& field)
  {
    auto* label = Gtk::make_managed<Gtk::Label>(text);
    label->set_halign(Gtk::Align::END);
    label->set_mnemonic_widget(field);
    field.set_hexpand(true);
    page.attach(*label, 0, row);
    page.attach(field, 1, row);
    return *label;
  }
} // namespace

BottleNewAssistant::BottleNewAssistant()
{
  set_title("Create a New Machine");
  set_default_size(600, 390);
  set_modal(true);
  WindowKeys::close_on_escape(*this);

  auto* layout = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 16);
  layout->set_margin(16);
  set_child(*layout);

  auto* steps = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
  for (unsigned i = 0; i < step_labels.size(); ++i)
  {
    if (i != 0)
    {
      auto* line = Gtk::make_managed<Gtk::Separator>(Gtk::Orientation::HORIZONTAL);
      line->set_hexpand(true);
      line->set_valign(Gtk::Align::CENTER);
      steps->append(*line);
    }
    steps->append(step_labels[i]);
    step_pages[i].set_orientation(Gtk::Orientation::VERTICAL);
    step_pages[i].set_spacing(8);
    pages.add(step_pages[i]);
  }
  layout->append(*steps);
  layout->append(*Gtk::make_managed<Gtk::Separator>());

  pages.set_vexpand(true);
  pages.set_transition_type(Gtk::StackTransitionType::SLIDE_LEFT_RIGHT);
  pages.set_transition_duration(160);
  layout->append(pages);
  create_runner_page(step_pages[0]);
  create_machine_page(step_pages[1]);
  create_settings_page(step_pages[2]);
  create_progress_page(step_pages[3]);

  actions.append(cancel_button);
  cancel_button.set_hexpand(true);
  cancel_button.set_halign(Gtk::Align::START);
  actions.append(back_button);
  next_button.add_css_class("suggested-action");
  actions.append(next_button);
  layout->append(actions);

  next_button.signal_clicked().connect(sigc::mem_fun(*this, &BottleNewAssistant::advance));
  back_button.signal_clicked().connect([this] { show_step(step == Step::Settings ? Step::Machine : Step::Runner); });
  cancel_button.signal_clicked().connect([this] { close(); });
  signal_close_request().connect(
      [this]
      {
        if (step != Step::Creating)
          reset();
        return true;
      },
      false);

  refresh_wine_runner_list();
  reset();
}

void BottleNewAssistant::create_runner_page(Gtk::Box& page)
{
  auto& grid = add_form(page, "Choose a Wine runner", "Use System Wine or select Manage to download another Wine build.");
  MachineForm::configure_runner(wine_runner_combobox);
  add_field(grid, 0, "Wine Runner:", wine_runner_combobox);
  grid.attach(manage_runners_button, 2, 0);
  runner_notice.set_wrap(true);
  runner_notice.set_xalign(0);
  grid.attach(runner_notice, 1, 1, 2);

  wine_runner_combobox.signal_changed().connect(sigc::mem_fun(*this, &BottleNewAssistant::refresh_windows_version_list));
  manage_runners_button.signal_clicked().connect(sigc::bind(manage_runners, this));
}

void BottleNewAssistant::set_default_storage(const std::string& path)
{
  default_storage = path;
  show_storage(path);
}

void BottleNewAssistant::show_storage(const std::string& path)
{
  storage_entry.set_text(path);
  storage_entry.set_tooltip_text(path);
  storage_entry.set_position(-1);
  reset_storage.set_visible(path != default_storage);
  std::error_code error;
  const auto space = std::filesystem::space(path, error);
  const Glib::ustring label = path == default_storage ? "Default location" : "Custom location";
  storage_hint.set_text(label + " (" + (error ? Glib::ustring("space unavailable") : Glib::format_size(space.available) + " available") + ")");
}

void BottleNewAssistant::create_machine_page(Gtk::Box& page)
{
  auto& grid = add_form(page, "Name your machine", "Choose the Windows version your application needs.");
  add_field(grid, 0, "Name:", name_entry);
  add_field(grid, 1, "Windows Version:", windows_version_combobox);
  auto* location = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
  location->set_margin_top(12);
  add_field(grid, 2, "Storage location:", *location).set_margin_top(12);
  storage_entry.set_editable(false);
  storage_entry.set_hexpand(true);
  location->append(storage_entry);
  auto* browse = Gtk::make_managed<Gtk::Button>();
  browse->set_icon_name("folder-open-symbolic");
  browse->set_tooltip_text("Choose the parent folder for this machine");
  location->append(*browse);
  reset_storage.set_icon_name("edit-undo-symbolic");
  reset_storage.set_tooltip_text("Use the default storage location");
  location->append(reset_storage);
  storage_hint.set_xalign(0);
  storage_hint.add_css_class("dim-label");
  grid.attach(storage_hint, 1, 3);
  reset_storage.signal_clicked().connect([this] { show_storage(default_storage); });
  browse->signal_clicked().connect(
      [this]
      {
        auto dialog = Gtk::FileDialog::create();
        dialog->set_title("Choose a storage folder");
        dialog->set_initial_folder(Gio::File::create_for_path(storage_entry.get_text()));
        dialog->select_folder(*this,
                              [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result)
                              {
                                try
                                {
                                  const auto path = dialog->select_folder_finish(result)->get_path();
                                  if (path.empty())
                                    storage_hint.set_text("Choose a local folder or mounted drive.");
                                  else
                                    show_storage(path);
                                }
                                catch (const Gtk::DialogError&)
                                {
                                }
                                catch (const Glib::Error& error)
                                {
                                  storage_hint.set_text(error.what());
                                }
                              });
      });
  name_entry.set_activates_default(true);
  name_entry.signal_changed().connect(
      [this]
      {
        if (step == Step::Machine)
          next_button.set_sensitive(name_entry.get_text_length() != 0);
      });
}

void BottleNewAssistant::create_settings_page(Gtk::Box& page)
{
  auto& grid = add_form(page, "Machine settings", "Most applications work with the default settings.");
  for (int i = BottleTypes::AudioDriverStart; i < BottleTypes::AudioDriverEnd; i++)
    audio_driver_combobox.append(std::to_string(i), BottleTypes::to_string(BottleTypes::AudioDriver(i)));

  add_field(grid, 0, "Audio Driver:", audio_driver_combobox);
  grid.attach(virtual_desktop_check, 1, 1);
  auto& resolution = add_field(grid, 2, "Window Resolution:", virtual_desktop_resolution_entry);
  auto* cpu_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
  cpu_row->append(cpu_limit_check);
  cpu_row->append(cpu_limit_spin);
  cpu_limit_check.set_tooltip_text("Limit the number of logical CPUs available to Wine and its runner");
  cpu_limit_spin.set_numeric(true);
  cpu_limit_spin.set_width_chars(4);
  cpu_limit_spin.set_increments(1, 1);
  cpu_limit_check.signal_toggled().connect([this] { cpu_limit_spin.set_sensitive(cpu_limit_check.get_active()); });
  grid.attach(*cpu_row, 1, 3);
  grid.attach(disable_gecko_mono_check, 1, 4);

  auto update_resolution = [this, &resolution]
  {
    const bool enabled = virtual_desktop_check.get_active();
    resolution.set_sensitive(enabled);
    virtual_desktop_resolution_entry.set_sensitive(enabled);
  };
  virtual_desktop_check.signal_toggled().connect(update_resolution);
  update_resolution();
}

void BottleNewAssistant::create_progress_page(Gtk::Box& page)
{
  page.set_valign(Gtk::Align::CENTER);
  spinner.set_size_request(32, 32);
  spinner.set_halign(Gtk::Align::CENTER);
  page.append(spinner);
  page.append(*Gtk::make_managed<Gtk::Label>("Creating your machine…"));
}

void BottleNewAssistant::show_step(Step target)
{
  step = target;
  const auto index = static_cast<unsigned>(step);
  for (unsigned i = 0; i < step_labels.size(); ++i)
  {
    auto& label = step_labels[i];
    if (i == index)
    {
      label.add_css_class("heading");
      label.remove_css_class("dim-label");
    }
    else
    {
      label.remove_css_class("heading");
      label.add_css_class("dim-label");
    }
  }

  pages.set_visible_child(step_pages[index]);
  const bool creating = step == Step::Creating;
  actions.set_visible(!creating);
  set_deletable(!creating);
  if (creating)
  {
    unset_default_widget();
    spinner.start();
    return;
  }

  back_button.set_visible(step != Step::Runner);
  next_button.set_label(step == Step::Settings ? "Create" : "Next");
  next_button.set_sensitive(step != Step::Machine || name_entry.get_text_length() != 0);
  set_default_widget(next_button);
  if (step == Step::Machine)
    name_entry.grab_focus();
  else if (step == Step::Runner)
    wine_runner_combobox.grab_focus();
  else
    audio_driver_combobox.grab_focus();
}

void BottleNewAssistant::advance()
{
  switch (step)
  {
  case Step::Runner:
    show_step(Step::Machine);
    break;
  case Step::Machine:
    if (name_entry.get_text_length() != 0)
      show_step(Step::Settings);
    break;
  case Step::Settings:
    show_step(Step::Creating);
    create_requested.emit(get_result());
    break;
  case Step::Creating:
    break;
  }
}

void BottleNewAssistant::reset()
{
  set_visible(false);
  spinner.stop();
  name_entry.set_text("");
  wine_runner_combobox.set_active_id("system");
  windows_version_combobox.set_active_id(std::to_string(BottleTypes::DefaultBottleIndex));
  audio_driver_combobox.set_active_id(std::to_string(BottleTypes::DefaultAudioDriverIndex));
  virtual_desktop_check.set_active(false);
  int available = 1;
  try
  {
    available = std::max(1, static_cast<int>(Helper::get_allowed_cpu_ids().size()));
  }
  catch (const std::runtime_error&)
  {
    // Leave CPU limiting disabled when affinity cannot be determined.
  }
  cpu_limit_check.set_active(false);
  cpu_limit_check.set_sensitive(available > 1);
  cpu_limit_spin.set_sensitive(false);
  cpu_limit_spin.set_range(1, available);
  cpu_limit_spin.set_value(std::min(4, available));
  disable_gecko_mono_check.set_active(false);
  virtual_desktop_resolution_entry.set_text(MachineForm::default_resolution);
  show_step(Step::Runner);
}

/**
 * \brief (Re)fill the wine runner combobox with: System Wine & the installed Wine runners.
 * Keeps the current selection when possible. Also called when the set of installed runners changed.
 */
void BottleNewAssistant::refresh_wine_runner_list()
{
  Glib::ustring previous_selection = wine_runner_combobox.get_active_id();
  wine_runner_combobox.remove_all();
  runner_supports_win32_.clear();
  wine_runner_combobox.append("system", "System Wine (default)");
  for (const WineRunner::InstalledRunner& runner : WineRunnerManager::get_installed_runners())
  {
    Glib::ustring text = runner.display_name;
    if (!runner.wine_version.empty())
      text += " (Wine " + runner.wine_version + ")";
    // The absolute wine binary directory doubles as unique combobox ID (it can never collide with "system")
    wine_runner_combobox.append(runner.bin_dir, text);
    runner_supports_win32_[runner.bin_dir] = runner.supports_win32;
  }
  if (previous_selection.empty() || !wine_runner_combobox.set_active_id(previous_selection))
  {
    wine_runner_combobox.set_active_id("system");
  }
}

/**
 * \brief (Re)fill the Windows version combobox, filtered by the currently selected Wine runner.
 * Runners whose supported backend cannot create a true WINEARCH=win32 prefix (WoW64 or GE-Proton)
 * offer only 64-bit Windows versions. System Wine and regular runners offer the full list.
 */
void BottleNewAssistant::refresh_windows_version_list()
{
  const Glib::ustring runner_id = wine_runner_combobox.get_active_id();
  bool only_64bit = false;
  if (runner_id != "system" && !runner_id.empty())
  {
    auto it = runner_supports_win32_.find(runner_id);
    only_64bit = (it != runner_supports_win32_.end()) && !it->second;
  }

  runner_notice.set_visible(only_64bit);
  const Glib::ustring previous_selection = windows_version_combobox.get_active_id();
  windows_version_combobox.remove_all();
  for (std::vector<BottleTypes::WindowsAndBit>::iterator it = BottleTypes::SupportedWindowsVersions.begin();
       it != BottleTypes::SupportedWindowsVersions.end(); ++it)
  {
    if (only_64bit && (*it).second != BottleTypes::Bit::win64)
      continue;
    auto index = std::distance(BottleTypes::SupportedWindowsVersions.begin(), it);
    windows_version_combobox.append(std::to_string(index), BottleTypes::to_string((*it).first) + " (" + BottleTypes::to_string((*it).second) + ')');
  }
  // Keep the previous selection when it survives the filter, otherwise fall back to a sensible 64-bit default
  if (previous_selection.empty() || !windows_version_combobox.set_active_id(previous_selection))
  {
    windows_version_combobox.set_active_id(std::to_string(BottleTypes::DefaultBottleIndex));
  }
}

NewBottleStruct BottleNewAssistant::get_result()
{
  std::string::size_type sz;
  auto windows_version = WineDefaults::WindowsOs;
  auto bit = BottleTypes::Bit::win32;
  auto audio = WineDefaults::AudioDriver;
  auto name = name_entry.get_text();
  auto vd_res = Glib::ustring("");
  auto disable_gecko_mono = false;
  auto wine_bin_path = Glib::ustring("");

  // An installed Wine runner selection carries the wine binary directory as ID ("system" = system Wine)
  const Glib::ustring runner_id = wine_runner_combobox.get_active_id();
  if (runner_id != "system" && !runner_id.empty())
  {
    wine_bin_path = runner_id;
  }

  try
  {
    size_t win_bit_index = size_t(std::stoi(windows_version_combobox.get_active_id(), &sz));
    const auto& [windows_version_value, bit_value] = BottleTypes::SupportedWindowsVersions.at(win_bit_index);
    windows_version = windows_version_value;
    bit = bit_value;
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

  bool isDesktopEnabled = virtual_desktop_check.get_active();
  if (isDesktopEnabled)
  {
    vd_res = virtual_desktop_resolution_entry.get_text();
  }
  else
  {
    // Just empty
    vd_res = "";
  }

  disable_gecko_mono = disable_gecko_mono_check.get_active();

  try
  {
    size_t audio_index = size_t(std::stoi(audio_driver_combobox.get_active_id(), &sz));
    audio = BottleTypes::AudioDriver(audio_index);
  }
  // Ignore the catches
  catch (const std::runtime_error& error)
  {
  }
  catch (const std::invalid_argument& e)
  {
  }
  catch (const std::out_of_range& e)
  {
  }
  const int cpu_core_limit = cpu_limit_check.get_active() ? cpu_limit_spin.get_value_as_int() : 0;
  return {name, storage_entry.get_text().raw(), windows_version, bit, vd_res, disable_gecko_mono, cpu_core_limit, audio, wine_bin_path};
}

/**
 * \brief Triggered when the bottle is fully created (signal from the bottle manager thread)
 */
void BottleNewAssistant::bottle_created()
{
  const Glib::ustring created_prefix = Glib::build_filename(storage_entry.get_text(), name_entry.get_text());
  reset();
  new_bottle_finished.emit(created_prefix);
}

void BottleNewAssistant::creation_failed(const Glib::ustring& reason)
{
  spinner.stop();
  show_step(Step::Machine);
  auto dialog = Gtk::AlertDialog::create("Could not create machine");
  dialog->set_detail(reason);
  dialog->show(*this);
}
