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
#include "shortcut_label.h"
#include "umu_launcher_manager.h"
#include "window_keys.h"

#include <iostream>

/**
 * \brief Constructor
 * \param parent Reference to parent GTK Window
 */
CreateShortcutWindow::CreateShortcutWindow(Gtk::Window& parent)
    : vbox(Gtk::Orientation::VERTICAL, 12),
      description_label("Choose where to add each shortcut."),
      close_button("Close"),
      preparation_dialog_(*this),
      active_bottle_(nullptr)
{
  set_transient_for(parent);
  set_title("Create Menu or Desktop Shortcuts");
  set_default_size(600, 400);
  set_modal(true);
  WindowKeys::close_on_escape(*this);

  vbox.set_margin(12);
  description_label.set_xalign(0);
  description_label.set_wrap(true);

  app_list_box.set_selection_mode(Gtk::SelectionMode::NONE);
  app_list_box.set_can_focus(false);
  scrolled_window.set_child(app_list_box);
  scrolled_window.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
  scrolled_window.set_vexpand(true);
  scrolled_window.set_hexpand(true);
  scrolled_window.set_has_frame(true);
  close_button.set_halign(Gtk::Align::END);

  vbox.append(description_label);
  vbox.append(scrolled_window);
  vbox.append(close_button);
  set_child(vbox);

  close_button.signal_clicked().connect(sigc::mem_fun(*this, &CreateShortcutWindow::on_close_button_clicked));
  preparation_finished_.connect(sigc::mem_fun(*this, &CreateShortcutWindow::on_preparation_finished));

  // Keep the window available for the next export.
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
 * \param[in] applications Applications including their stable shortcut IDs
 */
void CreateShortcutWindow::set_applications(const std::vector<ApplicationData>& applications)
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
  for (const auto& app : applications_)
  {
    auto* row_box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    row_box->set_margin(6);
    row_box->append(make_shortcut_label(app));

    auto add_button = [this, &app, row_box](const char* title, const char* icon, const char* tooltip, bool desktop)
    {
      auto* button = Gtk::make_managed<Gtk::Button>();
      auto* content = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
      auto* image = Gtk::make_managed<Gtk::Image>();
      auto* label = Gtk::make_managed<Gtk::Label>(title);
      image->set_from_icon_name(icon);
      content->append(*image);
      content->append(*label);
      button->set_child(*content);
      button->set_tooltip_text(tooltip);
      button->set_valign(Gtk::Align::CENTER);
      button->signal_clicked().connect(
          [this, app, desktop, label]()
          {
            if (on_create_clicked(app, desktop))
              label->set_text("Added ✓");
          });
      row_box->append(*button);
    };
    add_button("To Menu", "view-app-grid-symbolic", "Add a shortcut to your applications menu", false);
    add_button("To Desktop", "video-display-symbolic", "Add a shortcut to your desktop", true);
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
 * \param[in] app Application to export
 * \param[in] to_desktop If true add to the desktop, otherwise to the applications menu
 */
bool CreateShortcutWindow::on_create_clicked(const ApplicationData& app, bool to_desktop)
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

    // Keep the request until the worker finishes preparing GE-Proton.
    pending_shortcut_ = {app, to_desktop};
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

          // Resume shortcut creation on the GTK thread, which also handles any error.
          preparation_finished_.emit();
        });
    return false;
  }

  return create_shortcut(app, to_desktop);
}

bool CreateShortcutWindow::create_shortcut(const ApplicationData& app, bool to_desktop)
{
  if (active_bottle_ == nullptr)
    return false;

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
  const auto& [app_name, comment, command, id] = app;
  std::string bottle_name = active_bottle_->name();

  // The writer disambiguates shortcuts that share this readable basename.
  std::string basename = "winegui-" + Helper::to_filename_part(bottle_name) + "-" + Helper::to_filename_part(app_name) + ".desktop";

  try
  {
    const auto exec_line =
        Helper::build_desktop_exec_line(active_bottle_->use_wine64(), active_bottle_->wine_location(), active_bottle_->wine_bin_path(), command,
                                        active_bottle_->env_vars(), active_bottle_->cpu_core_limit());

    if (!Helper::create_desktop_file(target_dir, basename, app_name, comment, exec_line, icon, bottle_name, to_desktop,
                                     active_bottle_->wine_location(), command, id))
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

  // A direct export has no visible row where we can show the success label.
  if (!get_visible())
  {
    auto dialog = Gtk::AlertDialog::create("Shortcut created");
    dialog->set_detail(app_name + (to_desktop ? " was added to your desktop." : " was added to your applications menu."));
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

  const auto& [app, to_desktop] = pending_shortcut_;
  create_shortcut(app, to_desktop);
}
