/**
 * Copyright (c) 2025 WineGUI
 *
 * \file    create_shortcut_window.cc
 * \brief   Create menu or desktop shortcuts (.desktop files) for applications Window class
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
#include "create_shortcut_window.h"
#include "bottle_item.h"
#include "helper.h"
#include "umu_launcher_manager.h"

#include <iostream>

/**
 * \brief Constructor
 * \param parent Reference to parent GTK Window
 */
CreateShortcutWindow::CreateShortcutWindow(Gtk::Window& parent)
    : vbox(Gtk::Orientation::VERTICAL, 4),
      header_label("Create menu or desktop shortcuts"),
      description_label("For each application below, add a shortcut to your applications menu or to your desktop."),
      close_button("Close"),
      preparation_dialog_(*this),
      active_bottle_(nullptr)
{
  set_transient_for(parent);
  set_title("Create Application shortcuts");
  set_default_size(600, 500);
  set_modal(true);

  Pango::FontDescription fd_label;
  fd_label.set_size(12 * PANGO_SCALE);
  fd_label.set_weight(Pango::Weight::BOLD);
  auto font_label = Pango::Attribute::create_attr_font_desc(fd_label);
  Pango::AttrList attr_list_header_label;
  attr_list_header_label.insert(font_label);
  header_label.set_attributes(attr_list_header_label);
  header_label.set_margin_top(5);
  header_label.set_margin_bottom(5);

  description_label.set_margin_bottom(5);
  description_label.set_wrap(true);

  app_list_box.set_selection_mode(Gtk::SelectionMode::NONE);
  app_list_box.set_can_focus(false);
  scrolled_window.set_child(app_list_box);
  scrolled_window.set_policy(Gtk::PolicyType::AUTOMATIC, Gtk::PolicyType::AUTOMATIC);
  scrolled_window.set_vexpand(true);
  scrolled_window.set_hexpand(true);
  scrolled_window.set_margin_start(6);
  scrolled_window.set_margin_end(6);

  hbox_buttons.set_orientation(Gtk::Orientation::HORIZONTAL);
  hbox_buttons.set_spacing(4);
  hbox_buttons.set_halign(Gtk::Align::END);
  hbox_buttons.set_margin(6);
  hbox_buttons.append(close_button);

  vbox.append(header_label);
  vbox.append(description_label);
  vbox.append(scrolled_window);
  vbox.append(hbox_buttons);
  set_child(vbox);

  // Signals
  close_button.signal_clicked().connect(sigc::mem_fun(*this, &CreateShortcutWindow::on_close_button_clicked));
  preparation_finished_.connect(sigc::mem_fun(*this, &CreateShortcutWindow::on_preparation_finished));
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
CreateShortcutWindow::~CreateShortcutWindow()
{
  preparation_cancelled_.store(true);
  if (preparation_thread_ && preparation_thread_->joinable())
    preparation_thread_->join();
}

/**
 * \brief Signal handler when a new bottle is set in the main window
 * \param[in] bottle Current active bottle
 */
void CreateShortcutWindow::set_active_bottle(BottleItem* bottle)
{
  active_bottle_ = bottle;
}

/**
 * \brief Signal handler for resetting the active bottle to null
 */
void CreateShortcutWindow::reset_active_bottle()
{
  active_bottle_ = nullptr;
}

/**
 * \brief Provide the list of applications that will be shown, before showing the window
 * \param[in] applications Vector of (name, description, command) tuples
 */
void CreateShortcutWindow::set_applications(const std::vector<ShortcutAppData>& applications)
{
  applications_ = applications;
}

/**
 * \brief Override show, which (re)builds the application list
 */
void CreateShortcutWindow::show()
{
  clear_list();
  populate_list();
  present();
}

/**
 * \brief Remove all rows from the application list box
 */
void CreateShortcutWindow::clear_list()
{
  auto child = app_list_box.get_first_child();
  while (child != nullptr)
  {
    auto next = child->get_next_sibling();
    app_list_box.remove(*child);
    child = next;
  }
}

/**
 * \brief Build one row per application, each with a "To Menu" and "To Desktop" button
 */
void CreateShortcutWindow::populate_list()
{
  for (const auto& [name, description, command] : applications_)
  {
    auto* row_box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    row_box->set_margin_top(4);
    row_box->set_margin_bottom(4);
    row_box->set_margin_start(6);
    row_box->set_margin_end(6);

    // Name (+ description) label, expanding to push the buttons to the right
    Glib::ustring label_text = "<b>" + name + "</b>";
    if (!description.empty())
      label_text += "\n<small>" + description + "</small>";
    auto* label = Gtk::make_managed<Gtk::Label>();
    label->set_markup(label_text);
    label->set_halign(Gtk::Align::START);
    label->set_xalign(0.0);
    label->set_hexpand(true);
    row_box->append(*label);

    auto* menu_button = Gtk::make_managed<Gtk::Button>("To Menu");
    menu_button->set_tooltip_text("Add a shortcut to your applications menu");
    menu_button->set_valign(Gtk::Align::CENTER);
    auto* desktop_button = Gtk::make_managed<Gtk::Button>("To Desktop");
    desktop_button->set_tooltip_text("Add a shortcut to your desktop");
    desktop_button->set_valign(Gtk::Align::CENTER);

    // Capture the app data by value for each button
    Glib::ustring cap_name = name;
    Glib::ustring cap_description = description;
    std::string cap_command = command;
    menu_button->signal_clicked().connect(
        [this, cap_name, cap_description, cap_command, menu_button]()
        {
          if (on_create_clicked(cap_name, cap_description, cap_command, false))
            menu_button->set_label("Added ✓");
        });
    desktop_button->signal_clicked().connect(
        [this, cap_name, cap_description, cap_command, desktop_button]()
        {
          if (on_create_clicked(cap_name, cap_description, cap_command, true))
            desktop_button->set_label("Added ✓");
        });

    row_box->append(*menu_button);
    row_box->append(*desktop_button);
    app_list_box.append(*row_box);
  }
}

/**
 * \brief Triggered when close button is clicked
 */
void CreateShortcutWindow::on_close_button_clicked()
{
  set_visible(false);
}

void CreateShortcutWindow::show_creation_error(const Glib::ustring& detail)
{
  auto dialog = Gtk::AlertDialog::create("Could not create shortcut");
  dialog->set_detail(detail);
  dialog->show(get_visible() ? *this : *get_transient_for());
}

/**
 * \brief Create a host shortcut (.desktop file) for a single application
 * \param[in] name Application name
 * \param[in] description Application description
 * \param[in] command Application command
 * \param[in] to_desktop If true add to the desktop, otherwise to the applications menu
 */
bool CreateShortcutWindow::on_create_clicked(const Glib::ustring& name, const Glib::ustring& description, const std::string& command, bool to_desktop)
{
  if (!active_bottle_ || active_bottle_->broken())
  {
    show_creation_error(active_bottle_ ? active_bottle_->problem() : Glib::ustring("Select a Windows machine first."));
    return false;
  }

  if (Helper::is_geproton_runner(active_bottle_->wine_bin_path()) && active_bottle_->bit() == BottleTypes::Bit::win32)
  {
    show_creation_error("GE-Proton supports only 64-bit WineGUI bottles. Select a regular Wine runner for this 32-bit bottle.");
    return false;
  }

  if (Helper::is_geproton_runner(active_bottle_->wine_bin_path()) && !UmuLauncherManager::is_ready())
  {
    if (preparation_thread_ && preparation_thread_->joinable())
      return false;
    pending_shortcut_ = {name, description, command, to_desktop};
    preparation_cancelled_.store(false);
    {
      std::lock_guard<std::mutex> lock(preparation_mutex_);
      preparation_error_.clear();
    }
    preparation_dialog_.set_message("Preparing GE-Proton support", "Downloading and verifying the required components...");
    preparation_dialog_.set_cancelable(false);
    preparation_dialog_.set_pulsing();
    preparation_dialog_.set_transient_for(get_visible() ? *this : *get_transient_for());
    preparation_dialog_.present();
    preparation_thread_ = std::make_unique<std::thread>(
        [this]()
        {
          try
          {
            UmuLauncherManager::ensure_installed(&preparation_cancelled_);
          }
          catch (const std::exception& error)
          {
            std::cerr << "ERROR: Could not prepare the managed GE-Proton launcher for a shortcut: " << error.what() << std::endl;
            std::lock_guard<std::mutex> lock(preparation_mutex_);
            preparation_error_ = UmuLauncherManager::user_error_message();
          }
          preparation_finished_.emit();
        });
    return false;
  }

  return create_shortcut(name, description, command, to_desktop);
}

bool CreateShortcutWindow::create_shortcut(const Glib::ustring& name, const Glib::ustring& description, const std::string& command, bool to_desktop)
{
  if (active_bottle_ == nullptr)
    return false;

  // Resolve the target directory
  std::string target_dir;
  if (to_desktop)
  {
    target_dir = Glib::get_user_special_dir(Glib::UserDirectory::DESKTOP);
    if (target_dir.empty())
      target_dir = Glib::build_filename(Glib::get_home_dir(), "Desktop");
  }
  else
  {
    target_dir = Glib::build_filename(Glib::get_user_data_dir(), "applications");
  }

  std::string icon = Helper::get_image_location("logo_big.png");
  std::string app_name = name;
  std::string comment = description;
  std::string bottle_name = active_bottle_->name();

  // Sanitized, deterministic file name so re-creating overwrites rather than duplicates
  std::string basename = "winegui-" + Helper::to_filename_part(bottle_name) + "-" + Helper::to_filename_part(app_name) + ".desktop";

  try
  {
    const auto exec_line =
        Helper::build_desktop_exec_line(active_bottle_->use_wine64(), active_bottle_->wine_location(), active_bottle_->wine_bin_path(), command,
                                        active_bottle_->env_vars(), active_bottle_->cpu_core_limit());
    if (!Helper::create_desktop_file(target_dir, basename, app_name, comment, exec_line, icon, bottle_name, to_desktop,
                                     active_bottle_->wine_location(), command))
    {
      show_creation_error("Could not write the shortcut file to disk.");
      return false;
    }
  }
  catch (const std::exception& error)
  {
    show_creation_error(error.what());
    return false;
  }

  // Refreshing the desktop database is optional on minimal desktops.
  if (!to_desktop)
  {
    try
    {
      Glib::spawn_async("", {"update-desktop-database", target_dir}, Glib::SpawnFlags::SEARCH_PATH);
    }
    catch (const Glib::Error& error)
    {
      std::cerr << "Could not refresh the desktop database: " << error.what() << std::endl;
    }
  }
  if (!get_visible())
  {
    auto dialog = Gtk::AlertDialog::create("Shortcut created");
    dialog->set_detail(name + (to_desktop ? " was added to your desktop." : " was added to your applications menu."));
    dialog->show(*get_transient_for());
  }
  return true;
}

void CreateShortcutWindow::on_preparation_finished()
{
  if (preparation_thread_ && preparation_thread_->joinable())
    preparation_thread_->join();
  preparation_thread_.reset();
  preparation_dialog_.hide();

  std::string error_message;
  {
    std::lock_guard<std::mutex> lock(preparation_mutex_);
    error_message = preparation_error_;
  }
  if (!error_message.empty())
  {
    show_creation_error(error_message);
    return;
  }

  const auto& [name, description, command, to_desktop] = pending_shortcut_;
  create_shortcut(name, description, command, to_desktop);
}
