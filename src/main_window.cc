/**
 * Copyright (c) 2019-2025 WineGUI
 *
 * \file    main_window.cc
 * \brief   Main WineGUI window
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
#include "main_window.h"
#include "general_config_file.h"
#include "gtkmm/enums.h"
#include "helper.h"
#include "preferences_window.h"
#include "project_config.h"
#include "wine_runner_manager.h"
#include <algorithm>
#include <filesystem>
#include <iterator>

// Shared by the Machine menu and the context menu on each machine.
Glib::RefPtr<Gio::Menu> MainWindow::machine_actions_menu()
{
  auto actions = Gio::Menu::create();
  actions->append("Edit", "win.edit_bottle");
  actions->append("Configure", "win.configure_bottle");
  actions->append("Clone", "win.clone_bottle");
  actions->append("Run Program", "win.run");
  actions->append("Delete Machine", "win.remove_bottle");
  return actions;
}

/**
 * \brief Constructor
 */
MainWindow::MainWindow()
    : Gtk::ApplicationWindow(),
      main_paned(Gtk::Orientation::HORIZONTAL),
      window_settings(),
      busy_dialog_(*this),
      info_dialog_(*this, DialogWindow::DialogType::INFO),
      warning_dialog_(*this, DialogWindow::DialogType::WARNING),
      error_dialog_(*this, DialogWindow::DialogType::ERROR),
      question_dialog_(*this, DialogWindow::DialogType::QUESTION),
      unknown_menu_item_name_("- Unknown menu item -"),
      unknown_desktop_item_name_("- Unknown desktop item -"),
      general_config_data_(GeneralConfigFile::read_config_file()),
      thread_check_version_(nullptr)
{
  // Set some Window properties
  set_title("WineGUI - Wine Manager");
  set_default_size(1120, 800);

  // Menu actions
  add_action("new_bottle", sigc::mem_fun(*this, &MainWindow::on_new_bottle_button_clicked));
  add_action("run", sigc::mem_fun(*this, &MainWindow::on_run_button_clicked));
  add_action("report_issue", sigc::mem_fun(*this, &MainWindow::on_report_issue));
  add_action("list_issues", sigc::mem_fun(*this, &MainWindow::on_issue_tickets));
  add_action("check_version", sigc::mem_fun(*this, &MainWindow::on_check_version));
  // Shared machine actions for the dashboard and menus
  add_action("remove_bottle", [this]() { delete_bottle.emit(this); });
  add_action("edit_bottle", [this]() { show_edit_window.emit(); });
  add_action("clone_bottle", [this]() { show_clone_window.emit(); });
  add_action("configure_bottle", [this]() { show_configure_window.emit(); });
  add_action("open_c_drive", [this]() { open_c_drive.emit(); });
  add_action("reboot_bottle", [this]() { reboot_bottle.emit(); });
  add_action("update_bottle", [this]() { update_bottle.emit(); });
  add_action("open_log_file", [this]() { open_log_file.emit(); });
  add_action("kill_processes", [this]() { kill_running_processes.emit(); });

  add_action("export_shortcut", sigc::mem_fun(*this, &MainWindow::on_create_shortcut_button_clicked));
  build_panels();
  build_dashboard();
  set_child(root);
  poll = Glib::signal_timeout().connect(
      [this]()
      {
        refresh_snapshot();
        return true;
      },
      2000);
  metrics_timer = Glib::signal_timeout().connect(
      [this]()
      {
        collect_metrics();
        return true;
      },
      100);

  // Reset the right panel to default values
  reset_detailed_info();

  // Load window settings from gsettings schema file
  load_stored_window_settings();

  // Machine selection
  bottles_listbox.signal_row_selected().connect(sigc::mem_fun(*this, &MainWindow::on_bottle_row_clicked));

  // Machine and application actions
  // New button pressed signal
  new_button.signal_clicked().connect(sigc::mem_fun(*this, &MainWindow::on_new_bottle_button_clicked));
  new_bottle_assistant_.create_requested.connect(new_bottle);
  // Connect the new bottle assistant signal to the mainWindow signal
  new_bottle_assistant_.new_bottle_finished.connect(finished_new_bottle);
  // Forward the manage wine runners request from the assistant
  new_bottle_assistant_.manage_runners.connect(show_wine_runner_window);

  add_app_list_button.signal_clicked().connect(show_add_app_window);
  refresh_app_list_button.signal_clicked().connect(sigc::mem_fun(*this, &MainWindow::on_refresh_app_list_button_clicked));
  app_list_search_entry.signal_search_changed().connect(sigc::mem_fun(*this, &MainWindow::filter_apps));

  bottles_context_menu.set_menu_model(machine_actions_menu());
  // Parent the popover to the (stable) scrolled window rather than the list box itself: the list box
  // clears its children on every refresh, which conflicts with a manually-parented popover living inside it.
  bottles_context_menu.set_parent(scrolled_window_bottles_listbox);
  bottles_context_menu.set_has_arrow(false);

  // Dispatch signals
  error_message_check_version_dispatcher_.connect(sigc::mem_fun(*this, &MainWindow::on_error_message_check_version));
  info_message_check_version_dispatcher_.connect(sigc::mem_fun(*this, &MainWindow::on_info_message_check_version));
  new_version_available_dispatcher_.connect(sigc::mem_fun(*this, &MainWindow::on_new_version_available));
  check_version_finished_dispatcher_.connect(sigc::mem_fun(*this, &MainWindow::cleanup_check_version_thread));

  // Check for update without (error) messages, when app is idle
  if (general_config_data_.check_for_updates_startup)
    Glib::signal_idle().connect_once(sigc::bind(sigc::mem_fun(*this, &MainWindow::check_version_update), false), Glib::PRIORITY_DEFAULT_IDLE);
  // Check once if it can find the wine binary during start-up
  Glib::signal_idle().connect_once(sigc::mem_fun(*this, &MainWindow::check_wine_binary), Glib::PRIORITY_DEFAULT_IDLE);
  // Window closed signal
  signal_close_request().connect(sigc::mem_fun(*this, &MainWindow::on_delete_window), false);
}

/**
 * \brief Destructor
 */
MainWindow::~MainWindow()
{
  launch_lifetime.reset();
  // Avoid zombies
  this->cleanup_check_version_thread();
  // Unparent the manually-parented context menu popovers to avoid a GTK warning on destruction
  metrics_timer.disconnect();
  poll.disconnect();
  redraw.disconnect();
  if (cancelled)
    *cancelled = true;
  bottles_context_menu.unparent();
}

/**
 * \brief Set a list of bottles to the left panel
 * \param[in] bottles - Wine Bottle item list
 */
void MainWindow::set_wine_bottles(std::list<BottleItem>& bottles)
{
  bundled_app_icons.clear();
  machine_search.set_text("");
  // Clear whole listbox
  auto child = bottles_listbox.get_first_child();
  while (child != nullptr)
  {
    auto next = child->get_next_sibling();
    bottles_listbox.remove(*child);
    child = next;
  }

  for (BottleItem& bottle : bottles)
  {
    bottles_listbox.append(bottle);

    // Right-click (secondary button) context menu on the bottle row
    auto right_click = Gtk::GestureClick::create();
    right_click->set_button(GDK_BUTTON_SECONDARY);
    right_click->signal_pressed().connect([this, bottle_ptr = &bottle](int /*n_press*/, double x, double y)
                                          { on_bottle_row_right_click(bottle_ptr, x, y); });
    bottle.add_controller(right_click);
  }

  update_status();
  refresh_snapshot();
}

/**
 * \brief Set provided bottle as current selected row (if nothing was selected yet)
 * \param[in] bottle - Wine Bottle item object
 */
void MainWindow::select_row_bottle(BottleItem& bottle)
{
  if (!bottle.is_selected())
    this->bottles_listbox.select_row(bottle);

  // Also scroll the list so the selected row becomes visible (eg. when a new bottle is
  // created and selected further down the list). Defer to an idle handler so the row and
  // its parent have been (re)allocated a size before we compute its position.
  Glib::signal_idle().connect_once(sigc::track_object(
      [this]()
      {
        auto row = selected_machine();
        if (!row)
          return;
        auto adjustment = this->scrolled_window_bottles_listbox.get_vadjustment();
        if (!adjustment)
          return;

        // Translate the top of the row into the coordinate space of the list box.
        double row_x = 0.0;
        double row_y = 0.0;
        if (!row->translate_coordinates(this->bottles_listbox, 0.0, 0.0, row_x, row_y))
          return;

        const double row_height = static_cast<double>(row->get_height());
        const double page_size = adjustment->get_page_size();
        const double value = adjustment->get_value();

        // Only scroll when the row is (partially) outside of the visible area.
        if (row_y < value)
          adjustment->set_value(row_y);
        else if (row_y + row_height > value + page_size)
          adjustment->set_value(row_y + row_height - page_size);
      },
      *this));
}

/**
 * \brief Reset the detailed info panel
 */
void MainWindow::reset_detailed_info()
{
  dashboard.set_visible(false);
  empty.set_visible(true);
  name_label.set_text("");
  folder_name_label.set_text("");
  wine_bin_path_label.set_text("");
  window_version_label.set_text("");
  c_drive_location_label.set_text("");
  wine_version_label.set_text("");
  wine_location_label.set_text("");
  debug_log_level_label.set_text("");
  wine_last_changed_label.set_text("");
  audio_driver_label.set_text("");
  virtual_desktop_label.set_text("");
  description_label.set_text("");
  update_status();
  // Disable actions
  set_machine_actions_enabled(false);
}

/**
 * \brief Reset/clear application list
 */
void MainWindow::reset_application_list()
{
  redraw.disconnect();
  entries.clear();
  app_groups.clear();
  while (auto child = groups.get_first_child())
    groups.remove(*child);
  while (auto child = recent.get_first_child())
    recent.remove(*child);
  app_list_search_entry.set_text("");
}

/**
 * \brief Set the (latest) general config data
 * \param config_data The general config data
 */
void MainWindow::set_general_config(const GeneralConfigData& config_data)
{
  general_config_data_ = config_data;
  PreferencesWindow::apply_color_scheme(config_data.color_scheme);
  machine_header.set_visible(config_data.show_machine_header);
  machine_toolbar.set_left_aligned(!config_data.show_machine_header);
  machine_toolbar.set_large_buttons(config_data.large_toolbar_buttons);
  drawer_content.set_large(config_data.large_toolbar_buttons);
  if (config_data.large_toolbar_buttons)
    hero.remove_css_class("wg-compact");
  else
    hero.add_css_class("wg-compact");
  recent_section.set_visible(config_data.remember_recent_apps);
  if (!config_data.remember_recent_apps)
  {
    pending_history.clear();
    history.clear();
    launch_times.clear();
  }
}

/**
 * \brief Show info message. User can only click 'OK'.
 * \param[in] message Show this information message
 * \param[in] markup Support markup in message text (default: false)
 */
void MainWindow::show_info_message(const Glib::ustring& message, bool markup)
{
  info_dialog_.set_message(message, markup);
  // Defer present in all cases (during main window initialization at startup, but also later during bottle saving, which trigger wine window briefly)
  // Deferring the present() call ensures the dialog is centered correctly relatieve to the main window.
  Glib::signal_idle().connect_once([this]() { info_dialog_.present(); }, Glib::PRIORITY_DEFAULT_IDLE);
}

/**
 * \brief Show warning message. User can only click 'OK'.
 * \param[in] message Show this warning message
 * \param[in] markup Support markup in message text (default: false)
 */
void MainWindow::show_warning_message(const Glib::ustring& message, bool markup)
{
  warning_dialog_.set_message(message, markup);
  // Defer present in all cases (during main window initialization at startup, but also later during bottle saving, which trigger wine window briefly)
  // Deferring the present() call ensures the dialog is centered correctly relatieve to the main window.
  Glib::signal_idle().connect_once([this]() { warning_dialog_.present(); }, Glib::PRIORITY_DEFAULT_IDLE);
}

/**
 * \brief Show an error message with the provided text. User can only click 'OK'.
 * \param[in] message Show this error message
 * \param[in] markup Support markup in message text (default: false)
 */
void MainWindow::show_error_message(const Glib::ustring& message, bool markup)
{
  error_dialog_.set_message(message, markup);
  // Defer present in all cases (during main window initialization at startup, but also later during bottle saving, which trigger wine window briefly)
  // Deferring the present() call ensures the dialog is centered correctly relatieve to the main window.
  Glib::signal_idle().connect_once([this]() { error_dialog_.present(); }, Glib::PRIORITY_DEFAULT_IDLE);
}

/**
 * \brief Question dialog (Yes/No message)
 * \param[in] message Show this message during confirmation
 * \param[in] markup Support markup in message text (default: false)
 * \return Pointer to a newly allocated DialogWindow object, it will close itself (destroy) when the user clicks 'Yes' or 'No'
 */
DialogWindow* MainWindow::show_question_dialog(Gtk::Window* parent, const Glib::ustring& message, bool markup)
{
  // new gtk::manage DialogWindow with question dialog and return the pointer
  DialogWindow* dialog = Gtk::manage(new DialogWindow(*parent, DialogWindow::DialogType::QUESTION, message, markup));
  // Defer present in all cases (during main window initialization at startup, but also later during bottle saving, which trigger wine window briefly)
  // Deferring the present() call ensures the dialog is centered correctly relatieve to the main window.
  Glib::signal_idle().connect_once([dialog]() { dialog->present(); }, Glib::PRIORITY_DEFAULT_IDLE);

  return dialog;
}

/**
 * \brief Show busy indicator, with another parent
 * \param[in] parent Parent GTK Window (set to be the GTK transient for)
 * \param[in] message Given the user more information what is going on
 */
void MainWindow::show_busy_install_dialog(Gtk::Window& parent, const Glib::ustring& message)
{
  busy_dialog_.set_message("Installing software", message);
  busy_dialog_.set_transient_for(parent);
  busy_dialog_.present();
}

/**
 * \brief Show nontechnical first-use preparation progress for GE-Proton.
 */
void MainWindow::show_busy_geproton_dialog()
{
  busy_dialog_.set_message("Preparing GE-Proton support", "Preparing the GE-Proton runtime for first use...");
  busy_dialog_.set_transient_for(*this);
  busy_dialog_.set_cancelable(false);
  busy_dialog_.set_pulsing();
  busy_dialog_.present();
}

/**
 * \brief Hide the busy dialog again
 */
void MainWindow::hide_busy_dialog()
{
  busy_dialog_.hide();
}

/**
 * \brief Signal when the new button is clicked in the top toolbar/menu
 */
void MainWindow::on_new_bottle_button_clicked()
{
  // Refresh the wine runner list (the installed set may have changed)
  new_bottle_assistant_.set_default_storage(general_config_data_.default_folder);
  new_bottle_assistant_.refresh_wine_runner_list();
  new_bottle_assistant_.set_transient_for(*this);
  new_bottle_assistant_.present();
}

/**
 * \brief Refresh the wine runner list of the new bottle assistant (called when the set of installed runners changed)
 */
void MainWindow::refresh_wine_runner_assistant()
{
  new_bottle_assistant_.refresh_wine_runner_list();
}

/**
 * \brief Handler when the bottle is created, notify the new bottle assistant.
 * Pass through the signal from the dispatcher to the 'new bottle assistant'.
 */
void MainWindow::on_new_bottle_created()
{
  new_bottle_assistant_.bottle_created();
}

void MainWindow::on_new_bottle_failed(const Glib::ustring& reason)
{
  new_bottle_assistant_.creation_failed(reason);
}

/**
 * \brief Signal when the Run Program... button is clicked in top toolbar/menu
 */
void MainWindow::on_run_button_clicked()
{
  if (!check_runner(RunnerAction::Launch))
    return;
  auto dialog = Gtk::FileDialog::create();
  dialog->set_title("Please choose a file");
  dialog->set_modal(true);
  {
    auto folder = Gio::File::create_for_path(c_drive_location_label.get_text());
    if (!folder->get_path().empty())
    {
      dialog->set_initial_folder(folder);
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
                   string path = file->get_path();
                   // Just guess based on extension
                   string ext = path.substr(path.find_last_of(".") + 1);
                   // To lower case
                   std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
                   if (ext == "exe")
                   {
                     run_executable.emit(path, false);
                   }
                   else if (ext == "msi")
                   {
                     // Run as MSI (true=MSI)
                     run_executable.emit(path, true);
                   }
                   else
                   {
                     // fall-back: try run as Exe
                     run_executable.emit(path, false);
                   }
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
 * \brief Triggered when the user pressed the application list refresh button
 */
void MainWindow::on_refresh_app_list_button_clicked()
{
  Gtk::ListBoxRow* selected_row = bottles_listbox.get_selected_row();
  if (selected_row)
  {
    // Refresh the current app list
    const auto* current_bottle = dynamic_cast<BottleItem*>(selected_row);
    set_application_list(*current_bottle);
  }
}

/**
 * \brief Just hide the main window
 */
void MainWindow::on_hide_window()
{
  set_visible(false);
}

/**
 * \brief When the report issue button is pressed
 */
void MainWindow::on_report_issue()
{
  if (!Gio::AppInfo::launch_default_for_uri("https://github.com/winegui/WineGUI/issues/new"))
  {
    this->show_error_message("Could not open browser.");
  }
}

/**
 * \brief Open issue tickets on GitLab
 */
void MainWindow::on_issue_tickets()
{
  if (!Gio::AppInfo::launch_default_for_uri("https://gitlab.melroy.org/melroy/winegui/-/issues"))
  {
    this->show_error_message("Could not open browser.");
  }
}

/**
 * \brief When the check version button is pressed
 */
void MainWindow::on_check_version()
{
  check_version_update(true); // Also show message when versions matches
}

void MainWindow::on_exec_failure()
{
  show_error_message("Wine could not start the selected Windows application.");
}

/************************
 * Private methods      *
 ************************/

/**
 * \brief Change detailed window on listbox row clicked event
 * \param row Row that is selected/clicked
 */
void MainWindow::on_bottle_row_clicked(Gtk::ListBoxRow* row)
{
  // Release search focus before a broken configuration disables the panel.
  app_list_search_entry.set_visible(false);
  auto current_bottle = dynamic_cast<BottleItem*>(row);
  if (current_bottle)
  {
    center_scroll.get_vadjustment()->set_value(0);
    set_detailed_info(*current_bottle);
    set_application_list(*current_bottle);
  }
  else
  {
    reset_detailed_info();
    reset_application_list();
  }
  active_bottle.emit(current_bottle);
}

/**
 * \brief Show the bottle row context menu at the right-click position, making the clicked bottle the active one
 * \param[in] bottle The bottle row that was right-clicked
 * \param[in] x The x coordinate of the click, relative to the bottle row
 * \param[in] y The y coordinate of the click, relative to the bottle row
 */
void MainWindow::on_bottle_row_right_click(BottleItem* bottle, double x, double y)
{
  if (bottle == nullptr)
    return;

  // Select the right-clicked row first, so it becomes the active bottle. This makes the
  // Edit/Clone/Configure/Delete actions operate on the bottle the user actually clicked.
  if (!bottle->is_selected())
    bottles_listbox.select_row(*bottle);

  // Translate the click position to the scrolled window (context menu parent) coordinate space
  double dest_x = x;
  double dest_y = y;
  bottle->translate_coordinates(scrolled_window_bottles_listbox, x, y, dest_x, dest_y);
  Gdk::Rectangle rect(static_cast<int>(dest_x), static_cast<int>(dest_y), 1, 1);
  bottles_context_menu.set_pointing_to(rect);
  bottles_context_menu.popup();
}

/**
 * \brief Triggered when the user pressed the create shortcut button.
 * Provides the create shortcut window with the full list of applications and shows it.
 */
void MainWindow::on_create_shortcut_button_clicked()
{
  if (compact)
    drawer_panel.popdown();

  if (!check_runner(RunnerAction::Shortcut))
    return;
  auto shortcuts = get_all_applications();
  if (shortcuts.empty())
  {
    show_warning_message("There are no applications to create a shortcut for.");
    return;
  }
  prepare_create_shortcut.emit(shortcuts);
  show_create_shortcut_window.emit();
}

/**
 * \brief Preserve custom application IDs when exporting shortcuts from the list.
 */
std::vector<ApplicationData> MainWindow::get_all_applications() const
{
  std::vector<ApplicationData> shortcuts;
  shortcuts.reserve(entries.size());
  std::ranges::transform(entries, std::back_inserter(shortcuts), &Entry::data);
  return shortcuts;
}

/**
 * \brief Show error messages from the version check thread
 */
void MainWindow::on_error_message_check_version()
{
  this->cleanup_check_version_thread();

  {
    std::lock_guard<std::mutex> lock(error_message_mutex_);
    show_error_message(error_message_);
  }
}

/**
 * \brief Show info messages from the version check thread
 */
void MainWindow::on_info_message_check_version()
{
  this->cleanup_check_version_thread();

  {
    std::lock_guard<std::mutex> lock(info_message_mutex_);
    show_info_message(info_message_);
  }
}

/**
 * \brief Show new version available dialog from the version check thread
 */
void MainWindow::on_new_version_available()
{
  this->cleanup_check_version_thread();

  std::lock_guard<std::mutex> lock(new_version_mutex_);
  const auto message = Glib::ustring::compose("<b>WineGUI %1 is available.</b>\nYou are using version %2.\n\n"
                                              "<a href=\"https://gitlab.melroy.org/melroy/winegui/-/releases\">Download the latest release</a>",
                                              Glib::Markup::escape_text(new_version_), Glib::Markup::escape_text(PROJECT_VER));
  show_info_message(message, true);
}

/**
 * \brief Called when Window is closed/exited
 */
bool MainWindow::on_delete_window()
{
  if (window_settings)
  {
    // Save the schema settings
    window_settings->set_int("width", get_width());
    window_settings->set_int("height", get_height());
    window_settings->set_boolean("maximized", is_maximized());
    window_settings->set_boolean("fullscreen", is_fullscreen());
    if (main_paned.get_position() > 0)
      window_settings->set_int("position-divider-paned", main_paned.get_position());
    if (!compact && container_paned.get_position() > 0)
    {
      docked_applications_width = container_paned.get_width() - center.get_width();
      window_settings->set_int("position-divider-container-paned", container_paned.get_position());
    }
    if (has_applications_width_setting && docked_applications_width > 0)
      window_settings->set_int("applications-width", docked_applications_width);
  }
  return false;
}

/**
 * \brief set the detailed info panel on the right
 * \param[in] bottle - Wine Bottle item object
 */
void MainWindow::set_detailed_info(const BottleItem& bottle)
{
  empty.set_visible(false);
  dashboard.set_visible(true);
  set_machine_actions_enabled(true);
  update_status();
  logo.set(bottle.logo());
  logo.set_pixel_size(48);
  architecture.set_text(BottleTypes::to_string(bottle.bit()));
  subtitle.set_text(BottleTypes::to_string(bottle.windows()) + " (" + BottleTypes::to_string(bottle.bit()) + ")");
  runner_subtitle.set_text("Wine " + bottle.wine_version());
  problem.set_visible(bottle.broken());
  problem.set_text(bottle.problem());
  const auto path = bottle.wine_location().raw();
  start_measurement(path);
  std::error_code ec;
  auto space = std::filesystem::space(path, ec);
  disk.set_visible(!ec && space.capacity > 0);
  if (disk.get_visible())
  {
    auto used = space.capacity - space.free;
    disk.set_value(double(used) / space.capacity);
    usage.set_text(Glib::format_size(used) + " / " + Glib::format_size(space.capacity));
  }
  else
    usage.set_text("Unavailable");
  auto override_state = [&](const string& dll)
  {
    try
    {
      return Helper::get_dll_override(path, dll) ? "Native override" : "Default";
    }
    catch (const std::runtime_error&)
    {
      return "Unknown";
    }
  };
  dxvk.set_text(override_state("*dxgi"));
  vkd3d.set_text(override_state("*d3d12"));
  // General
  name_label.set_text(bottle.name().empty() ? bottle.folder_name() : bottle.name());
  name_label.set_tooltip_text(name_label.get_text());
  folder_name_label.set_text(bottle.folder_name());
  // System
  Glib::ustring windows = BottleTypes::to_string(bottle.windows());

  window_version_label.set_text(windows);
  c_drive_location_label.set_text(bottle.wine_c_drive());
  // Wine details
  const Glib::ustring wine_version = bottle.wine_version();
  wine_version_label.set_text(wine_version);
  if (Helper::is_default_wine_bottle(bottle.wine_location()))
  {
    wine_location_label.set_text(bottle.wine_location() + " - ⚠ Default Wine prefix");
  }
  else
  {
    wine_location_label.set_text(bottle.wine_location());
  }

  Glib::ustring debug_log_level_str = BottleTypes::debug_log_level_to_string(bottle.debug_log_level());
  Glib::ustring wine_bin_path_text = "System Default";

  if (!bottle.wine_bin_path().empty())
  {
    // Show the runner display name when the path belongs to an installed Wine runner, otherwise the raw (custom) path
    if (std::optional<WineRunner::InstalledRunner> runner = WineRunnerManager::find_runner_by_bin_dir(bottle.wine_bin_path()))
    {
      wine_bin_path_text = runner->display_name;
    }
    else
    {
      wine_bin_path_text = bottle.wine_bin_path();
    }
  }
  const bool configured = bottle.config_error.empty();
  wine_bin_path_label.set_text(configured ? wine_bin_path_text : "Unknown");
  wine_bin_path_label.set_tooltip_text(
      configured ? Helper::get_runner_entrypoint_description(bottle.use_wine64(), bottle.wine_bin_path(), bottle.bit()) : "");
  debug_log_level_label.set_text(!configured ? "Unknown" : bottle.is_debug_logging() ? debug_log_level_str : "Disabled");
  wine_last_changed_label.set_text(bottle.wine_last_changed());
  // Audio
  audio_driver_label.set_text(BottleTypes::to_string(bottle.audio_driver()));
  Glib::ustring virtual_desktop_text = (bottle.virtual_desktop().empty()) ? "Disabled" : bottle.virtual_desktop();
  // Display
  virtual_desktop_label.set_text(virtual_desktop_text);
  Glib::ustring description_text = (bottle.description().empty()) ? "None" : bottle.description();
  // Description
  description_label.set_text(description_text);
}

/**
 * \brief Set application list
 * \param machine Selected machine
 */
void MainWindow::set_application_list(const BottleItem& machine)
{
  reset_application_list();
  const auto& prefix_path = machine.wine_location().raw();
  const auto& app_list = machine.app_list();
  const auto bit = machine.bit();
  load_launch_history(machine.library.machine_id);
  if (!machine.config_error.empty())
  {
    groups.append(*Gtk::make_managed<Gtk::Label>("Configuration unavailable"));
    return;
  }
  if (std::ranges::any_of(app_list, [](const auto& pair) { return pair.second.id.empty(); }))
    show_warning_message("Unable to save shortcut IDs. Check write access to winegui.ini and refresh the machine.");

  // First add the custom application items
  for (const auto& [_, app_data] : app_list)
  {
    string command = app_data.command;
    string icon = Helper::string_to_icon(command);
    add_application(app_data.name, app_data.description, command, icon);
    entries.back().group = "Custom";
    entries.back().data.id = app_data.id;
    entries.back().key = app_data.id.empty() ? string{} : "custom:" + app_data.id;
  }

  // Temporally store the list of menu item names,
  // used for checking for duplicates when adding desktop items
  std::set<std::string> menu_item_names;
  // Fill the application list (list view)
  // First the start menu apps/games (if present)
  try
  {
    auto menu_items = Helper::get_menu_items(prefix_path);
    for (const string& item : menu_items)
    {
      string name = unknown_menu_item_name_;
      bool is_icon_full_path = false;
      string icon, comment;
      // Only continue further if the item is not empty
      if (!item.empty())
      {
        size_t found = item.find_last_of('\\');
        size_t subtract = found + 5; // Remove the .lnk part as well using substr
        if (found != string::npos && item.length() >= subtract)
        {
          // Get the name only
          name = item.substr(found + 1, item.length() - subtract);
        }
        try
        {
          std::tie(icon, comment) = Helper::get_menu_program_icon_path_and_comment(item);
          is_icon_full_path = true;
        }
        catch (const Glib::FileError& error)
        {
          std::cerr << "WARN: Linux desktop file couldn't be found for menu item: " << item << std::endl;
        }
        catch (const std::runtime_error& error)
        {
          std::cerr << "WARN: Could not retrieve menu icon: " << error.what() << std::endl;
        }
        catch (const std::exception& error)
        {
          std::cerr << "ERROR: Something really went wrong trying to get the menu icon: " << error.what() << std::endl;
        }
        if (icon.empty())
        {
          // If desktop file could not be found; use the Windows shortcut (lnk) file to retrieve the target path
          // For example: "C:\Program Files\Game\game.exe (which will get an icon for the .exe file extension)
          try
          {
            icon = Helper::get_program_icon_from_shortcut_file(prefix_path, item);
            is_icon_full_path = false;
          }
          catch (const Glib::FileError& error)
          {
            std::cerr << "WARN: Windows shortcut file couldn't be found for menu item: " << item << std::endl;
          }
          catch (const std::runtime_error& error)
          {
            // Ignore if Windows target path could not be found
          }
          catch (const std::exception& error)
          {
            std::cerr << "ERROR: Something really went wrong trying to get the menu icon from the shortcut file: " << error.what() << std::endl;
          }
        }
      }
      else
      {
        std::cerr << "WARN: Menu item is empty, so expect an unknown menu item." << std::endl;
      }
      // Fall-back (keep in mind, menu item has almost always a .lnk file extension)
      if (icon.empty())
      {
        icon = Helper::string_to_icon(item);
        is_icon_full_path = false;
      }
      add_application(name, comment, item, icon, is_icon_full_path);
      entries.back().key = "detected:" + Glib::Checksum::compute_checksum(Glib::Checksum::Type::SHA256, item);
      // Also add the name to your list, used for finding duplicates when adding desktop files
      if (name != unknown_menu_item_name_)
        menu_item_names.insert(name);
    }
  }
  catch (const std::runtime_error& error)
  {
    cout << "Error: " << error.what() << std::endl;
  }

  // Secondly, the desktop items
  try
  {
    auto desktop_items = Helper::get_desktop_items(prefix_path);
    for (const auto& [value_name, value_data] : desktop_items)
    {
      string name = unknown_desktop_item_name_;
      if (!value_data.empty())
      {
        size_t found = value_data.find_last_of('\\');
        size_t subtract = found + 5; // Remove the .lnk part as well using substr
        if (found != string::npos && value_data.length() >= subtract)
        {
          // Get the name only
          name = value_data.substr(found + 1, value_data.length() - subtract);
        }
      }
      else
      {
        std::cerr << "ERROR: Desktop value data is empty, so expect the desktop item to not work." << std::endl;
      }

      // Only add the desktop item if the item is not found in the list of menu items
      if (menu_item_names.find(name) == menu_item_names.end())
      {
        string icon;
        bool is_icon_full_path = false;
        // Only continue further if the value name is not empty
        if (!value_name.empty())
        {
          try
          {
            icon = Helper::get_desktop_program_icon_path(prefix_path, value_name);
            is_icon_full_path = true;
          }
          catch (const Glib::FileError& error)
          {
            std::cerr << "WARN: Linux desktop file couldn't be found for desktop item: " << value_name << std::endl;
          }
          if (icon.empty())
          {
            // If desktop file could not be found; use the Windows shortcut (lnk) file to retrieve the target path
            // For example: "C:\Program Files\Game\game.exe (which will get an icon for the .exe file extension)
            try
            {
              icon = Helper::get_program_icon_from_shortcut_file(prefix_path, value_name);
              is_icon_full_path = false; // just to be sure
            }
            catch (const Glib::FileError& error)
            {
              std::cerr << "WARN: Windows shortcut file couldn't be found for desktop item: " << value_name << std::endl;
            }
            catch (const std::runtime_error& error)
            {
              // Ignore if Windows target path could not be found
            }
          }
        }
        else
        {
          std::cerr << "WARN: Desktop value name is empty, expect a fallback desktop icon." << std::endl;
        }
        // Fall-back (keep in mind, desktop item are almost always a .desktop file extension)
        if (icon.empty())
        {
          icon = Helper::string_to_icon(value_name);
          is_icon_full_path = false;
        }
        add_application(name, "", value_data, icon, is_icon_full_path);
        entries.back().key = "detected:" + Glib::Checksum::compute_checksum(Glib::Checksum::Type::SHA256, value_data);
      }
    }
  }
  catch (const std::runtime_error& error)
  {
    cout << "Error: " << error.what() << std::endl;
  }

  const auto first_tool = entries.size();
  // Lastly, the additional programs
  add_application("Wine Config", "Wine configuration program", "winecfg", "winecfg");
  add_application("Uninstaller", "Remove programs", "uninstaller", "uninstaller");
  add_application("Control Panel", "Wine control panel", "control", "winecontrol");
  add_application("WineMine", "Wine Minesweeper single-player game", "winemine", "minesweeper");
  // The background download may still be running. Resolve the executable at launch or export.
  add_application("Winetricks", "Wine helper script to download and install various libraries", "winetricks --gui -q", "winetricks");
  add_application("Notepad", "Text editor", "notepad", "notepad");
  add_application("File Manager", "Wine File manager", "winefile", "winefile");
  add_application("Internet Explorer", "Wine Internet Explorer", "iexplore", "internet_explorer");
  add_application("Task Manager", "Task Manager", "taskmgr", "task_manager");
  add_application("File Explorer", "File explorer", "explorer", "file_explorer");
  add_application("Command Prompt", "Command-line interpreter", "wineconsole", "command_prompt");
  add_application("Registry editor", "Windows registry editor", "regedit", "regedit");
  add_application("Wine OLE View", "Windows OLE object viewer", "oleview", "oleview");
  // Only show the DXVK GPU test if the bundled test executable is found.
  // The bundled d3d11-triangle.exe is 64-bit, so it only runs on 64-bit bottles.
  string dxvk_test_location = Helper::get_dxvk_test_location();
  if (!dxvk_test_location.empty() && bit == BottleTypes::Bit::win64)
  {
    add_application("DXVK GPU Test", "Direct3D 11 GPU test + DXVK HUD", dxvk_test_location, "dxvk_test");
  }
  for (size_t i = first_tool; i < entries.size(); ++i)
  {
    entries[i].group = "Wine tools";
    entries[i].key = "tool:" + entries[i].key;
  }
  auto stale = [this](const string& key) { return key.starts_with("custom:") && std::ranges::find(entries, key, &Entry::key) == entries.end(); };
  if (std::erase_if(history, stale))
    save_launch_history();
  render_apps();
  render_recent();
}

/**
 * \brief Add a launcher to the selected machine
 * \param name Application name
 * \param description Application description
 * \param command Application command
 * \param icon Application icon (icon name or full path to icon)
 * \param is_icon_full_path (Optionally) Use icon as full path (default: false, meaning icon is only the icon file name)
 */
void MainWindow::add_application(const string& name, const string& description, const string& command, const string& icon, bool is_icon_full_path)
{
  Glib::RefPtr<Gdk::Texture> texture;
  // External shortcut icons can change independently of the bundled images.
  if (!is_icon_full_path)
  {
    if (auto it = bundled_app_icons.find(icon); it != bundled_app_icons.end())
      texture = it->second;
  }
  try
  {
    if (!texture)
    {
      const auto path = is_icon_full_path ? icon : Helper::get_image_location("apps/" + icon + ".png");
      texture = Gdk::Texture::create_for_pixbuf(Gdk::Pixbuf::create_from_file(path));
      if (!is_icon_full_path && texture)
        bundled_app_icons.emplace(icon, texture);
    }
  }
  catch (const Glib::Error& error)
  {
    // The row supplies a themed fallback when an icon is missing or unreadable.
    std::cerr << "ERROR: Could not find icon (" << icon << ") for app " << name << ": " << error.what() << std::endl;
  }

  entries.push_back({{name, description, command}, texture, "Detected", icon});
}

/**
 * \brief Helper method for cleaning the manage thread.
 */
void MainWindow::cleanup_check_version_thread()
{
  if (thread_check_version_)
  {
    if (thread_check_version_->joinable())
      thread_check_version_->join();
    delete thread_check_version_;
    thread_check_version_ = nullptr;
  }
}

/**
 * \brief Check if Wine is installed
 */
void MainWindow::check_wine_binary()
{
  int wineStatus = Helper::determine_wine_executable();
  if (wineStatus == -1)
  {
    // A system without system Wine is still fine when downloaded Wine runners are present (machines can use those)
    if (WineRunnerManager::get_installed_runners().empty())
    {
      show_error_message("Could not find the 'wine' binary in your system PATH.\n\nPlease install Wine and try again. Or download a Wine runner via "
                         "File -> Wine Runners.");
    }
  }
}

/**
 * \brief Check for WineGUI version, is there an update?
 * \param show_equal_or_error Also show message when the versions matches or an error occurs.
 */
void MainWindow::check_version_update(bool show_equal_or_error)
{
  if (thread_check_version_)
  {
    if (show_equal_or_error)
    {
      show_error_message("WineGUI version check is stilling running. Please try again later.");
    }
  }
  else
  {
    // Start the check version thread
    thread_check_version_ = new std::thread([this, show_equal_or_error] { check_version(show_equal_or_error); });
  }
}

/**
 * \brief Check WineGUI version (runs in thread)
 * \param[in] show_equal_or_error Also show message when the versions matches or an error occurs.
 */
void MainWindow::check_version(bool show_equal_or_error)
{
  string version = Helper::open_file_from_uri("https://winegui.melroy.org/latest_release.txt");
  // Remove new lines
  version.erase(std::remove(version.begin(), version.end(), '\n'), version.end());
  if (!version.empty())
  {
    // Is there a different version? Signal a new version available.
    if (version.compare(PROJECT_VER) != 0)
    {
      {
        std::lock_guard<std::mutex> lock(new_version_mutex_);
        new_version_ = version;
      }
      this->new_version_available_dispatcher_.emit(); // Will eventually show a dialog
      return;
    }
    else
    {
      if (show_equal_or_error)
      {

        {
          std::lock_guard<std::mutex> lock(info_message_mutex_);
          info_message_ = "WineGUI release is up-to-date. Well done!";
        }
        this->info_message_check_version_dispatcher_.emit();
        return;
      }
    }
  }
  else
  {
    if (show_equal_or_error)
    {
      {
        std::lock_guard<std::mutex> lock(error_message_mutex_);
        error_message_ = "We could not determine the latest WineGUI version. Try again later.";
      }
      this->error_message_check_version_dispatcher_.emit();
      return;
    }
  }
  this->check_version_finished_dispatcher_.emit(); // Clean-up the thread pointer
}

/**
 * \brief Load window settings from schema file
 */
void MainWindow::load_stored_window_settings()
{
  // Load schema settings file
  auto schema_source = Gio::SettingsSchemaSource::get_default()->lookup("org.melroy.winegui", true);
  // Can we find it?
  if (schema_source)
  {
    window_settings = Gio::Settings::create("org.melroy.winegui");

    // Apply global settings
    const int width = window_settings->get_int("width");
    const int height = window_settings->get_int("height");
    set_default_size(width, height);
    // A docked Applications pane would raise the minimum width of a restored narrow window.
    update_layout(width);
    if (window_settings->get_boolean("maximized"))
      maximize();
    if (window_settings->get_boolean("fullscreen"))
      fullscreen();
    int position_divider_paned = window_settings->get_int("position-divider-paned");
    Glib::VariantBase stored;
    main_paned.set_position(window_settings->get_user_value("position-divider-paned", stored) ? position_divider_paned : 210);
    // Older installations stored only the absolute divider position. It is
    // meaningful only if the saved window was wide enough to show both panes.
    has_applications_width_setting = schema_source->has_key("applications-width");
    if (has_applications_width_setting && window_settings->get_user_value("applications-width", stored))
      docked_applications_width = window_settings->get_int("applications-width");
    if (!compact)
    {
      if (docked_applications_width <= 0 && window_settings->get_user_value("position-divider-container-paned", stored))
        container_paned.set_position(window_settings->get_int("position-divider-container-paned"));
      else
        restore_applications_width(width);
    }
  }
  else
  {
    std::cerr << "Error: Gsettings schema file could not be found." << std::endl;
    // Fallback values
    main_paned.set_position(210);
    container_paned.set_position(1120 - 210 - 1 - default_applications_width);
  }
}
