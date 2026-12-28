/**
 * Copyright (c) 2019-2025 WineGUI
 *
 * \file    main_window.h
 * \brief   Main WineGUI window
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
#pragma once

#include "app_list_struct.h"
#include "bottle_item.h"
#include "bottle_new_assistant.h"
#include "busy_dialog.h"
#include "create_shortcut_window.h"
#include "dialog_window.h"
#include "general_config_struct.h"
#include "machine_status.h"
#include "overflow_toolbar.h"
#include "responsive_box.h"
#include <atomic>
#include <functional>
#include <future>
#include <gtkmm.h>
#include <iostream>
#include <list>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

using std::cout;
using std::endl;
using std::string;

/**
 * \class MainWindow
 * \brief Main GTK Application Window class
 */
class MainWindow : public Gtk::ApplicationWindow
{
public:
  // Signals
  sigc::signal<void(const Glib::ustring&)> finished_new_bottle; /*!< Finished signal after the bottle is created, with the new machine path */
  sigc::signal<void(BottleItem*)> active_bottle;                /*!< Set the active bottle in manager, based on the selected bottle */
  sigc::signal<void()> show_edit_window;                        /*!< show Edit window signal */
  sigc::signal<void()> show_clone_window;                       /*!< show Clone window signal */
  sigc::signal<void()> show_configure_window;                   /*!< show Settings window signal */
  sigc::signal<void(Gtk::Window*)> delete_bottle;               /*!< remove the active bottle signal (with parent window for the confirm dialog) */
  sigc::signal<void(ApplicationData)> edit_shortcut;
  sigc::signal<void(const string&)> remove_shortcut;
  sigc::signal<void()> show_add_app_window;                                 /*!< show add application window signal */
  sigc::signal<void(const Glib::ustring&)> show_remove_app_window;          /*!< show remove application window signal */
  sigc::signal<void(std::vector<ApplicationData>)> prepare_create_shortcut; /*!< provide the create shortcut window with the full app list */
  sigc::signal<void(const ApplicationData&, bool)> export_shortcut;
  sigc::signal<void()> show_create_shortcut_window;         /*!< show create shortcut window signal */
  sigc::signal<void(const NewBottleStruct&)> new_bottle;    /*!< Create new Wine Bottle Signal */
  sigc::signal<void(Gtk::Window*)> show_wine_runner_window; /*!< show Wine runner window signal (with parent window, eg. the modal assistant) */
  sigc::signal<void(string, bool)> run_executable;          /*!< Run an EXE or MSI application in Wine with provided filename */
  sigc::signal<void(string, string)> run_program;           /*!< Run program in Wine */
  sigc::signal<void()> open_c_drive;                        /*!< Open C: drive signal */
  sigc::signal<void()> reboot_bottle;                       /*!< Emulate reboot signal */
  sigc::signal<void()> update_bottle;                       /*!< Update Wine bottle signal */
  sigc::signal<void()> open_log_file;                       /*!< Open log file signal */
  sigc::signal<void()> kill_running_processes;              /*!< Kill all running processes signal */

  explicit MainWindow();
  virtual ~MainWindow();

  std::function<void(const string&)> launch_callback(const BottleItem& machine, const string& key);
  static Glib::RefPtr<Gio::Menu> machine_actions_menu();
  void set_wine_bottles(std::list<BottleItem>& bottles);
  void select_row_bottle(BottleItem& bottle);
  void refresh_wine_runner_assistant();
  void reset_detailed_info();
  void reset_application_list();
  void set_general_config(const GeneralConfigData& config_data);
  void show_info_message(const Glib::ustring& message, bool markup = false);
  void show_warning_message(const Glib::ustring& message, bool markup = false);
  void show_error_message(const Glib::ustring& message, bool markup = false);
  DialogWindow* show_question_dialog(Gtk::Window* parent, const Glib::ustring& message, bool markup = false);
  void show_busy_install_dialog(Gtk::Window& parent, const Glib::ustring& message);
  void show_busy_geproton_dialog();
  void hide_busy_dialog();

  // Signal handlers
  virtual void on_new_bottle_button_clicked();
  virtual void on_new_bottle_created();
  void on_new_bottle_failed(const Glib::ustring& reason);
  virtual void on_run_button_clicked();
  virtual void on_create_shortcut_button_clicked();
  virtual void on_refresh_app_list_button_clicked();
  virtual void on_hide_window();
  virtual void on_report_issue();
  virtual void on_issue_tickets();
  virtual void on_check_version();
  virtual void on_exec_failure();

protected:
  // Signal handlers
  void on_bottle_row_right_click(BottleItem* bottle, double x, double y);
  void on_error_message_check_version();
  void on_info_message_check_version();
  void on_new_version_available();
  bool on_delete_window();

  // Member functions
  std::vector<ApplicationData> get_all_applications() const;

  // Child widgets
  Gtk::Paned main_paned;                       /*!< The main paned panel */
  Glib::RefPtr<Gio::Settings> window_settings; /*!< Window settings to store our window settings, even during restarts */
  // Left widgets
  Gtk::ScrolledWindow scrolled_window_bottles_listbox; /*!< Scrolled Window container, which contains the listbox of bottles */
  Gtk::ListBox bottles_listbox;                        /*!< Listbox of Wine bottles in the left panel */
  Gtk::PopoverMenu bottles_context_menu;               /*!< Right-click context menu for a bottle row */
  ResponsiveBox root{[this](int width) { update_layout(width); }};
  ResponsiveBox center{[this](int width) { adapt_dashboard(width); }};
  Gtk::Box machines{Gtk::Orientation::VERTICAL};
  Gtk::Box dashboard{Gtk::Orientation::VERTICAL}, overview{Gtk::Orientation::VERTICAL, 14};
  Gtk::Box applications{Gtk::Orientation::VERTICAL}, groups{Gtk::Orientation::VERTICAL}, recent{Gtk::Orientation::VERTICAL};
  Gtk::Box tools{Gtk::Orientation::HORIZONTAL, 6};
  Gtk::Box recent_section{Gtk::Orientation::VERTICAL, 8};
  Gtk::Paned container_paned;
  Gtk::ScrolledWindow center_scroll, apps_scroll;
  Gtk::Box machine_header{Gtk::Orientation::HORIZONTAL, 6};
  OverflowToolbar machine_toolbar;
  Gtk::MenuButton drawer;
  ToolbarButtonContent drawer_content{"Applications", "view-list-symbolic"};
  Gtk::Popover drawer_panel;
  Gtk::SearchEntry machine_search, app_list_search_entry;
  MachineStatus machine_status{MachineStatus::Placement::Header};
  Gtk::Label machine_count, totals, running_total, subtitle, problem, architecture, dxvk, vkd3d, usage, prefix_size;
  Gtk::Label empty{"Select a machine or use + to create one"};
  Gtk::Image logo;
  Gtk::Label runner_subtitle;
  Gtk::LevelBar disk;
  Gtk::Box hero{Gtk::Orientation::HORIZONTAL, 6}, top_cards{Gtk::Orientation::HORIZONTAL, 12}, bottom_cards{Gtk::Orientation::HORIZONTAL, 12};
  sigc::connection poll, redraw, metrics_timer;
  std::future<std::set<string>> snapshot;
  std::set<string> running;
  std::future<std::pair<string, string>> measurement;
  std::shared_ptr<std::atomic_bool> cancelled;
  bool compact = false;
  // Include the draggable separator when saving and restoring the Applications width.
  static constexpr int default_applications_width = 250;
  int docked_applications_width = 0;
  bool has_applications_width_setting = false;
  string measured_path;
  struct Entry
  {
    ApplicationData data;
    Glib::RefPtr<Gdk::Texture> icon;
    string group, key;
  };
  std::vector<Entry> entries;
  std::map<string, Glib::RefPtr<Gdk::Texture>> bundled_app_icons;
  struct AppGroup
  {
    string name;
    Gtk::Box& header;
    Gtk::ToggleButton& toggle;
    Gtk::Label& title;
    std::vector<std::pair<Gtk::Widget*, Glib::ustring>> rows;
  };
  std::vector<AppGroup> app_groups;
  Gtk::Label no_matches{"No matching applications"};
  std::set<string> collapsed;
  std::vector<string> history;
  string history_path;
  void load_launch_history(const string& machine_id);
  void save_launch_history();
  std::map<string, double> launch_times; // Unix seconds, with subsecond precision for concurrent launches.
  struct PendingLaunch
  {
    string path, key;
    double started = 0;
  };
  // The launcher owns the request, including when a tool handles its own errors.
  std::vector<std::weak_ptr<PendingLaunch>> pending_history;
  void forget_pending_launches(const string& key = {});
  void record_launch(const string& path, const string& key, double started);
  void add_app_actions(Gtk::Box& parent, Gtk::MenuButton& opener, const Entry& item, bool is_recent, bool runnable);
  void render_apps();
  void filter_apps();
  void render_recent();
  Gtk::Widget& app_row(const Entry& entry, bool is_recent);
  void launch(const Entry& entry);
  void update_status();
  void refresh_snapshot();
  void collect_metrics();
  void update_layout(int width);
  void restore_applications_width(int width);
  void adapt_dashboard(int width);
  void build_dashboard();
  void build_cards();
  void build_panels();
  void start_measurement(const string& path);
  BottleItem* selected_machine();
  enum class RunnerAction
  {
    Launch,
    Shortcut
  };
  bool check_runner(RunnerAction action);
  void show_runner_error(const BottleItem& machine, const Glib::ustring& reason, RunnerAction action);
  std::shared_ptr<int> launch_lifetime = std::make_shared<int>(0);
  // Detailed info labels on the right panel
  Gtk::Label name_label;              /*!< Bottle name */
  Gtk::Label folder_name_label;       /*!< Folder name */
  Gtk::Label wine_bin_path_label;     /*!< Wine binary path */
  Gtk::Label window_version_label;    /*!< Windows version text */
  Gtk::Label c_drive_location_label;  /*!< C:\ drive location text */
  Gtk::Label wine_version_label;      /*!< Wine version text */
  Gtk::Label wine_location_label;     /*!< Wine location text */
  Gtk::Label debug_log_level_label;   /*!< Debug log level text */
  Gtk::Label wine_last_changed_label; /*!< Last changed text */
  Gtk::Label audio_driver_label;      /*!< Audio driver text */
  Gtk::Label virtual_desktop_label;   /*!< Virtual desktop text */
  Gtk::Label description_label;       /*!< description text */

  // Toolbar buttons
  Gtk::Button new_button; /*!< New toolbar button */
  // Other various buttons
  Gtk::Button add_app_list_button;     /*!< Button that add shortcut item to application list */
  Gtk::Button refresh_app_list_button; /*!< Button that refreshes the application list */

private:
  // Dialogs
  BusyDialog busy_dialog_;                 /*!< Busy dialog, when the user should wait until install is finished */
  DialogWindow info_dialog_;               /*!< Info dialog, showing an info message */
  DialogWindow warning_dialog_;            /*!< Warning dialog, showing a warning message */
  DialogWindow error_dialog_;              /*!< Error dialog, showing an error message */
  DialogWindow question_dialog_;           /*!< Question dialog, showing a question message (yes/no) */
  mutable std::mutex info_message_mutex_;  /*!< Synchronizes access to info message using mutex */
  mutable std::mutex error_message_mutex_; /*!< Synchronizes access to error message using mutex */
  mutable std::mutex new_version_mutex_;   /*!< Synchronizes access to new version using mutex */
  Glib::ustring info_message_;
  Glib::ustring error_message_;
  string new_version_;
  string unknown_menu_item_name_;
  string unknown_desktop_item_name_;
  BottleNewAssistant new_bottle_assistant_; /*!< New bottle wizard (behind the "new" toolbar button) */
  GeneralConfigData general_config_data_;   /*!< General config data */
  std::thread* thread_check_version_;       /*!< Thread for checking version */
  // Dispatchers for handling signals from the thread towards a GUI thread
  Glib::Dispatcher error_message_check_version_dispatcher_;
  Glib::Dispatcher info_message_check_version_dispatcher_;
  Glib::Dispatcher new_version_available_dispatcher_;
  Glib::Dispatcher check_version_finished_dispatcher_;

  // Signal handlers
  void on_bottle_row_clicked(Gtk::ListBoxRow* row);

  // Private methods
  void set_detailed_info(const BottleItem& bottle);
  void set_application_list(const BottleItem& machine);
  void add_application(const string& name, const string& description, const string& command, const string& icon_name, bool is_icon_full_path = false);
  void cleanup_check_version_thread();
  void check_wine_binary();
  void check_version_update(bool show_equal_or_error = false);
  void check_version(bool show_equal_or_error);
  void load_stored_window_settings();
  void set_machine_actions_enabled(bool sensitive);
};
