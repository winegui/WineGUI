/**
 * Copyright (c) 2019-2025 WineGUI
 *
 * \file    dashboard.cc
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
#include "helper.h"
#include "main_window.h"
#include "overflow_toolbar.h"
#include <filesystem>

namespace
{
  Gtk::Box& box(Gtk::Box& parent, Gtk::Orientation orientation = Gtk::Orientation::HORIZONTAL, int gap = 6)
  {
    auto child = Gtk::make_managed<Gtk::Box>(orientation, gap);
    parent.append(*child);
    return *child;
  }

  Gtk::Label& heading(Gtk::Box& parent, const string& title)
  {
    auto label = Gtk::make_managed<Gtk::Label>(title);
    label->add_css_class("heading");
    label->set_xalign(0);
    label->set_hexpand(true);
    parent.append(*label);
    return *label;
  }

  void tool(Gtk::Box& parent, Gtk::Button& button, const string& icon, const string& tip)
  {
    button.set_icon_name(icon + "-symbolic");
    button.set_tooltip_text(tip);
    button.add_css_class("flat");
    parent.append(button);
  }

  Gtk::Box& pane_header(Gtk::Box& pane, const string& title, Gtk::SearchEntry& search, Gtk::Widget& list)
  {
    pane.add_css_class("wg-pane");
    auto& bar = box(pane, Gtk::Orientation::HORIZONTAL, 1);
    bar.set_margin(5);
    heading(bar, title);
    auto toggle = Gtk::make_managed<Gtk::Button>();
    tool(bar, *toggle, "system-search", "Search " + title);
    search.set_placeholder_text("Search " + title);
    search.set_margin(5);
    search.set_visible(false);
    pane.append(search);
    auto close = [&search, &list]()
    {
      search.set_text("");
      search.set_visible(false);
      list.grab_focus();
    };
    toggle->signal_clicked().connect(
        [&search, close]()
        {
          if (search.get_visible())
            close();
          else
          {
            search.set_visible(true);
            search.grab_focus();
          }
        });
    search.signal_stop_search().connect(close);
    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect(
        [&search](guint key, guint, Gdk::ModifierType mods)
        {
          if ((mods & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::ALT_MASK | Gdk::ModifierType::SUPER_MASK)) != Gdk::ModifierType{})
            return false;
          auto c = gdk_keyval_to_unicode(key);
          if (c == ' ' || !g_unichar_isprint(c))
            return false;
          search.set_visible(true);
          search.grab_focus();
          search.set_text(search.get_text() + Glib::ustring(1, c));
          search.set_position(-1);
          return true;
        },
        false);
    list.add_controller(keys);
    return bar;
  }

  void style()
  {
    auto css = Gtk::CssProvider::create();
    css->load_from_data(R"(
 /* Keep overlay thumbs near the edge. Adwaita otherwise enlarges both the thumb and its inset on hover. */
 scrollbar.overlay-indicator.vertical > range > trough {margin-left:1px;margin-right:1px;}
 scrollbar.overlay-indicator.horizontal > range > trough {margin-top:1px;margin-bottom:1px;}
 scrollbar.overlay-indicator.vertical > range > trough > slider {min-width:6px;}
 scrollbar.overlay-indicator.horizontal > range > trough > slider {min-height:6px;}

 /* Keep the compact GTK menu layout without changing other popovers. */
 menubar {padding:0;}
 menubar > item {border-radius:0;}
 menubar > item:hover, menubar > item:selected, menubar > item.active {
   background:transparent;box-shadow:inset 0 -3px @accent_bg_color;
 }
 menubar popover.menu > contents {border-radius:5px;box-shadow:0 2px 6px alpha(black,.25);}
 menubar popover.menu modelbutton {min-height:30px;border-radius:5px;}
 /* GTK can select the first row when the pointer is still on the menu bar. */
 menubar popover.menu modelbutton:selected:not(:hover):not(:focus-visible) {background-color:transparent;}

 /* Adwaita pads message dialogs only with client-side decorations. */
 window.dialog.message:not(.csd) > .dialog-vbox {padding-top:24px;}
 window.dialog.message:not(.csd) .dialog-action-area {margin:20px 24px 24px;border-spacing:12px;}

 .wg-pane, .wg-pane list {background-color:@sidebar_bg_color; color:@sidebar_fg_color;}
 /* Leave the grab area on the dashboard side of the one-pixel divider. */
 .wg-machine-split > separator.wide {min-width:5px;border:0;background:transparent;box-shadow:inset 1px 0 alpha(currentColor,.15);}
 .wg-app-split > separator.wide {min-width:5px;margin-right:1px;border:0;background:transparent;box-shadow:1px 0 alpha(currentColor,.15);}
 .wg-pane button.flat {min-width:20px;min-height:22px;padding:4px;}
 .wg-pane row {padding:0;border-radius:0;}
 .wg-pane row:selected {background-color:alpha(@accent_bg_color,.21);color:@sidebar_fg_color;}
 .wg-pane row:hover:not(:selected), .wg-recent > .wg-app:hover {background-color:alpha(currentColor,.06);}
 .wg-machine-bar {padding:5px 10px;}
 .wg-machine-toolbar > button.flat, .wg-drawer > button.flat {min-width:42px;padding:7px 10px;}
 .wg-machine-toolbar > button.flat label, .wg-drawer > button.flat label {font-size:0.92em;font-weight:500;}
 .wg-compact .wg-machine-toolbar > button.flat, .wg-compact .wg-drawer > button.flat {min-width:16px;padding:6px 9px;}
 .wg-compact .wg-machine-toolbar > button.image-button {min-width:20px;padding:6px 7px;}
 .wg-compact .wg-machine-toolbar > button.flat label, .wg-compact .wg-drawer > button.flat label {font-size:1em;}
 .wg-machine-toolbar > separator {min-width:1px;margin:9px 6px;background-color:alpha(currentColor,.18);}
 .wg-name {font-weight:bold;}
 .wg-secondary,.wg-pane .dim-label {opacity:.80;}
 .wg-app .dim-label {font-weight:normal;}
 .wg-app menubutton > button:not(:hover):not(:checked), .wg-pane button.wg-group:checked:not(:hover) {background:transparent;box-shadow:none;border-color:transparent;}
 .wg-pane button.wg-group {padding:6px 9px;}
 .wg-app menubutton > button {padding:3px;min-width:20px;min-height:22px;}

 .wg-state {border-radius:16px;padding:3px 8px;background-color:alpha(currentColor,.10);font-weight:normal;}
 .wg-disk {border-radius:5px;}
 .wg-disk block {border-radius:0;min-height:16px;}
 .wg-foot {padding:5px 12px;border-top:1px solid alpha(currentColor,.15);font-weight:normal;}
 .wg-app button.flat {padding:3px;}
 /* Highlight the whole recent row once, including its timestamp and actions. */
 .wg-recent > label {padding:10px;}
 .wg-recent > .wg-app {padding:0 10px 0 0;}
 .wg-recent > .wg-app + .wg-app {border-top:1px solid alpha(currentColor,.12);}
 .wg-recent > .wg-app > button.flat {padding:9px 3px 9px 12px;background:transparent;}
 /* In Applications, the launch button owns the space up to the pane edge. */
 .wg-pane .wg-app {padding:0 6px 0 0;background-color:transparent;}
 .wg-pane .wg-app > button.flat {margin-left:-1px;padding:5px 3px 5px 7px;border-radius:0 9px 9px 0;}
 )");
    Gtk::StyleContext::add_provider_for_display(Gdk::Display::get_default(), css, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  }
}

void MainWindow::build_panels()
{
  style();
  root.content.append(main_paned);
  main_paned.set_vexpand(true);
  // Confine the resize target to the separator so it cannot intercept scrollbar drags.
  main_paned.add_css_class("wg-machine-split");
  main_paned.set_wide_handle();
  main_paned.set_start_child(machines);
  main_paned.set_resize_start_child(false);
  main_paned.set_shrink_start_child(false);
  main_paned.set_end_child(container_paned);
  main_paned.set_shrink_end_child(false);
  // Keep the resize target inside the separator, off the application buttons.
  container_paned.add_css_class("wg-app-split");
  container_paned.set_wide_handle();
  container_paned.set_shrink_start_child(false);
  center.set_size_request(390, -1);
  container_paned.set_start_child(center);
  empty.set_vexpand(true);
  center.content.append(empty);
  center.content.append(dashboard);
  container_paned.set_end_child(applications);
  container_paned.set_resize_end_child(false);
  container_paned.set_shrink_end_child(false);
  machines.set_size_request(185, -1);
  applications.set_size_request(204, -1);
  for (auto scroll : {&scrolled_window_bottles_listbox, &apps_scroll, &center_scroll})
  {
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll->set_vexpand(true);
  }
  center_scroll.set_policy(Gtk::PolicyType::EXTERNAL, Gtk::PolicyType::AUTOMATIC);
  auto& bar = pane_header(machines, "Machines", machine_search, bottles_listbox);
  bar.insert_child_after(machine_count, *bar.get_first_child());
  machine_count.add_css_class("dim-label");
  tool(bar, new_button, "list-add", "New machine");
  machines.append(scrolled_window_bottles_listbox);
  scrolled_window_bottles_listbox.set_child(bottles_listbox);
  bottles_listbox.set_placeholder(*Gtk::make_managed<Gtk::Label>("No machines found"));
  bottles_listbox.set_filter_func(
      [this](Gtk::ListBoxRow* row)
      {
        const auto* b = static_cast<const BottleItem*>(row);
        auto text = b->name() + " " + b->folder_name() + " " + BottleTypes::to_string(b->windows());
        return text.casefold().find(machine_search.get_text().casefold()) != Glib::ustring::npos;
      });
  machine_search.signal_changed().connect(
      [this]()
      {
        bottles_listbox.invalidate_filter();
        if (auto selected = selected_machine(); selected && selected->get_child_visible())
          return;

        // A hidden selection must never remain the target of an action or accelerator.
        for (auto child = bottles_listbox.get_first_child(); child; child = child->get_next_sibling())
        {
          if (auto row = dynamic_cast<BottleItem*>(child); row && row->get_child_visible())
          {
            select_row_bottle(*row);
            return;
          }
        }
        bottles_listbox.unselect_all();
      });
  groups.set_focusable(true);
  auto& top = pane_header(applications, "Applications", app_list_search_entry, groups);
  tool(top, add_app_list_button, "list-add", "Add custom shortcut");
  auto create_shortcut = Gtk::make_managed<Gtk::Button>();
  tool(top, *create_shortcut, "insert-link", "Create desktop or menu shortcuts");
  create_shortcut->set_action_name("win.export_shortcut");
  tool(top, refresh_app_list_button, "view-refresh", "Refresh applications");
  applications.append(apps_scroll);
  apps_scroll.set_child(groups);
  drawer.add_css_class("wg-drawer");
  drawer.set_has_frame(false);
  drawer.set_child(drawer_content);
  drawer.set_tooltip_text("Show applications");
  drawer.set_popover(drawer_panel);
  drawer.set_visible(false);
  drawer_panel.set_halign(Gtk::Align::END);
  drawer_panel.set_position(Gtk::PositionType::BOTTOM);
  auto& footer = box(root.content);
  footer.add_css_class("wg-foot");
  auto monitor = Gtk::make_managed<Gtk::Image>();
  monitor->set_from_icon_name("computer-symbolic");
  auto play = Gtk::make_managed<Gtk::Image>();
  play->set_from_icon_name("media-playback-start-symbolic");
  play->add_css_class("success");
  play->set_margin_start(12);
  footer.append(*monitor);
  footer.append(totals);
  footer.append(*play);
  footer.append(running_total);
}

void MainWindow::build_dashboard()
{
  // Keep the machine header and actions accessible while the details scroll.
  dashboard.append(hero);
  dashboard.append(center_scroll);
  center_scroll.set_child(overview);
  hero.set_margin_bottom(14);
  hero.add_css_class("card");
  hero.add_css_class("wg-machine-bar");
  hero.append(machine_header);
  machine_header.append(logo);
  auto& identity = box(machine_header, Gtk::Orientation::VERTICAL, 4);
  identity.set_hexpand(true);
  auto& title = box(identity);
  name_label.add_css_class("title-2");
  name_label.set_max_width_chars(17);
  name_label.set_ellipsize(Pango::EllipsizeMode::END);
  name_label.set_xalign(0);
  title.append(name_label);
  title.append(machine_status);
  machine_status.set_valign(Gtk::Align::CENTER);
  subtitle.set_ellipsize(Pango::EllipsizeMode::END);
  subtitle.set_xalign(0);
  subtitle.add_css_class("dim-label");
  auto& details = box(identity);
  details.append(subtitle);
  runner_subtitle.add_css_class("dim-label");
  runner_subtitle.set_ellipsize(Pango::EllipsizeMode::END);
  details.append(runner_subtitle);
  auto& buttons = box(hero);
  machine_toolbar.add_css_class("wg-machine-toolbar");
  machine_toolbar.set_hexpand(true);
  // Keep the familiar visual order, but retain launch and configuration first when space is tight.
  machine_toolbar.add_button("New", "list-add-symbolic", "win.new_bottle", 6, "Create a Wine machine");
  machine_toolbar.add_button("Edit", "document-edit-symbolic", "win.edit_bottle", 3, "Edit machine settings");
  machine_toolbar.add_button("Clone", "edit-copy-symbolic", "win.clone_bottle", 4, "Duplicate this machine");
  machine_toolbar.add_separator();
  machine_toolbar.add_button("Configure", "preferences-system-symbolic", "win.configure_bottle", 2, "Install extra packages");
  machine_toolbar.add_button("Run Program", "media-playback-start-symbolic", "win.run", 1, "Run an EXE or MSI");
  machine_toolbar.add_separator();
  machine_toolbar.add_button("Reboot", "system-reboot-symbolic", "win.reboot_bottle", 7, "Simulate a Windows restart");
  machine_toolbar.add_button("Update Config", "view-refresh-symbolic", "win.update_bottle", 8, "Refresh Wine configuration");
  machine_toolbar.add_button("Kill Processes", "process-stop-symbolic", "win.kill_processes", 5, "Stop this machine’s processes");
  buttons.append(machine_toolbar);
  drawer.set_valign(Gtk::Align::CENTER);
  buttons.append(drawer);
  problem.set_wrap(true);
  problem.set_xalign(0);
  problem.add_css_class("error");
  overview.append(problem);
  build_cards();
  add_action("prefix_folder",
             [this]()
             {
               if (const auto* bottle = selected_machine())
               {
                 try
                 {
                   Gio::AppInfo::launch_default_for_uri(Gio::File::create_for_path(bottle->wine_location())->get_uri());
                 }
                 catch (const Glib::Error& e)
                 {
                   show_error_message(e.what());
                 }
               }
             });
  overview.append(tools);
  tools.append(*OverflowToolbar::make_button("Open C: Drive", "drive-harddisk-symbolic", "win.open_c_drive", "Browse the C: drive"));
  tools.append(*OverflowToolbar::make_button("Prefix Folder", "folder-open-symbolic", "win.prefix_folder", "Browse the Wine prefix"));
  tools.append(*OverflowToolbar::make_button("Open Log", "text-x-generic-symbolic", "win.open_log_file", "View the Wine log"));

  heading(recent_section, "Recently launched").add_css_class("title-3");
  recent.add_css_class("card");
  recent.add_css_class("wg-recent");
  recent.set_overflow(Gtk::Overflow::HIDDEN);
  recent_section.append(recent);
  overview.append(recent_section);
}

BottleItem* MainWindow::selected_machine()
{
  return dynamic_cast<BottleItem*>(bottles_listbox.get_selected_row());
}

void MainWindow::set_machine_actions_enabled(bool sensitive)
{
  auto b = selected_machine();
  const bool configured = sensitive && b && b->config_error.empty();
  const bool ready = configured && !b->broken();
  applications.set_sensitive(configured);
  std::dynamic_pointer_cast<Gio::SimpleAction>(lookup_action("remove_bottle"))->set_enabled(configured && !b->library.machine_id.empty());
  for (auto name : {"open_c_drive", "open_log_file"})
    std::dynamic_pointer_cast<Gio::SimpleAction>(lookup_action(name))->set_enabled(sensitive);
  for (auto name : {"run", "export_shortcut", "edit_bottle", "clone_bottle", "kill_processes"})
    std::dynamic_pointer_cast<Gio::SimpleAction>(lookup_action(name))->set_enabled(configured);
  for (auto name : {"configure_bottle", "reboot_bottle", "update_bottle"})
    std::dynamic_pointer_cast<Gio::SimpleAction>(lookup_action(name))->set_enabled(ready);
}

void MainWindow::update_status()
{
  int count = 0, live = 0;
  for (auto child = bottles_listbox.get_first_child(); child; child = child->get_next_sibling())
  {
    auto b = dynamic_cast<BottleItem*>(child);
    if (!b)
      continue;
    bool active = running.contains(b->wine_location().raw());
    b->update_state(active);
    ++count;
    if (active && !b->broken())
      ++live;
    if (b->is_selected())
      machine_status.update(b->broken(), active);
  }
  machine_count.set_text(std::to_string(count));
  totals.set_text(std::to_string(count) + (count == 1 ? " machine" : " machines"));
  running_total.set_text(std::to_string(live) + " running");
}

void MainWindow::refresh_snapshot()
{
  if (!snapshot.valid() && bottles_listbox.get_row_at_index(0))
    snapshot = std::async(std::launch::async, Helper::running_prefixes);
}

void MainWindow::start_measurement(const string& path)
{
  if (cancelled)
    *cancelled = true;
  measured_path = path;
  prefix_size.set_text("…");
  prefix_size.set_tooltip_text("Calculating prefix size…");
}

void MainWindow::collect_metrics()
{
  using namespace std::chrono_literals;
  if (snapshot.valid() && snapshot.wait_for(0s) == std::future_status::ready)
  {
    running = snapshot.get();
    update_status();
  }
  if (measurement.valid() && measurement.wait_for(0s) == std::future_status::ready)
  {
    auto [path, size] = measurement.get();
    if (path == measured_path && !*cancelled)
    {
      prefix_size.set_text(size);
      measured_path.clear();
    }
  }
  if (!measured_path.empty() && !measurement.valid())
  {
    cancelled = std::make_shared<std::atomic_bool>(false);
    measurement = std::async(std::launch::async,
                             [path = measured_path, stop = cancelled]()
                             {
                               namespace fs = std::filesystem;
                               std::error_code ec;
                               uintmax_t bytes = 0;
                               for (fs::recursive_directory_iterator it(path, ec), end; !ec && it != end && !*stop; it.increment(ec))
                               {
                                 if (fs::is_regular_file(it->symlink_status(ec)) && !ec)
                                   bytes += it->file_size(ec);
                                 if (ec)
                                   break;
                               }
                               return std::pair<string, string>{path, ec ? "Unavailable" : Glib::format_size(bytes).raw()};
                             });
  }
}

void MainWindow::update_layout(int width)
{
  const bool narrow = width < 980;
  if (compact == narrow)
    return;
  compact = narrow;
  drawer.set_visible(compact);
  if (compact)
  {
    docked_applications_width = container_paned.get_width() - center.get_width();
    // gtkmm 4.10 (Ubuntu 24.04) has no unset_end_child() helper.
    container_paned.property_end_child() = nullptr;
    drawer_panel.set_child(applications);
    applications.set_size_request(266, 350);
  }
  else
  {
    drawer_panel.popdown();
    drawer_panel.unset_child();
    applications.set_size_request(204, -1);
    container_paned.set_end_child(applications);
    restore_applications_width(width);
  }
}

void MainWindow::restore_applications_width(int width)
{
  const int sidebar = docked_applications_width > 0 ? docked_applications_width : default_applications_width;
  constexpr int machine_separator_width = 5; // Matches .wg-machine-split above.
  container_paned.set_position(std::max(390, width - main_paned.get_position() - sidebar - machine_separator_width));
}

void MainWindow::build_cards()
{
  for (auto row : {&top_cards, &bottom_cards})
  {
    overview.append(*row);
    row->set_homogeneous(true);
    row->set_vexpand(false);
  }
  auto card = [](Gtk::Box& row, const string& icon, const string& title)
  {
    auto& section = box(row, Gtk::Orientation::VERTICAL, 8);
    auto& header = box(section);
    auto image = Gtk::make_managed<Gtk::Image>();
    image->set_from_icon_name(icon + "-symbolic");
    header.append(*image);
    heading(header, title).add_css_class("title-3");

    auto& surface = box(section, Gtk::Orientation::VERTICAL, 0);
    surface.add_css_class("card");
    surface.set_vexpand(true);
    auto grid = Gtk::make_managed<Gtk::Grid>();
    grid->set_column_homogeneous(true);
    grid->set_column_spacing(12);
    grid->set_row_spacing(12);
    grid->set_margin(12);
    surface.append(*grid);
    return grid;
  };

  auto field = [](Gtk::Grid* grid, int column, int row, const string& key, Gtk::Label& value, int span = 1)
  {
    auto cell = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 3);
    auto label = Gtk::make_managed<Gtk::Label>(key);
    label->set_xalign(0);
    label->add_css_class("caption");
    label->add_css_class("dim-label");
    cell->append(*label);
    value.set_xalign(0);
    value.set_hexpand(true);
    value.set_ellipsize(Pango::EllipsizeMode::END);
    value.add_css_class("heading");
    value.property_label().signal_changed().connect([&value]() { value.set_tooltip_text(value.get_text()); });
    auto& line = box(*cell, Gtk::Orientation::HORIZONTAL, 12);
    line.append(value);
    grid->attach(*cell, column, row, span, 1);
    return &line;
  };

  auto system = card(top_cards, "computer", "System");
  field(system, 0, 0, "Windows", window_version_label);
  field(system, 1, 0, "Architecture", architecture);
  field(system, 0, 1, "Folder", folder_name_label);
  field(system, 1, 1, "Description", description_label);

  auto wine = card(top_cards, "preferences-system", "Wine");
  field(wine, 0, 0, "Version", wine_version_label);
  field(wine, 1, 0, "Binary", wine_bin_path_label);
  field(wine, 0, 1, "Logging", debug_log_level_label);
  field(wine, 1, 1, "Last changed", wine_last_changed_label);

  auto storage = card(bottom_cards, "drive-harddisk", "Storage");
  field(storage, 0, 0, "Prefix", wine_location_label);
  wine_location_label.set_ellipsize(Pango::EllipsizeMode::MIDDLE);
  field(storage, 1, 0, "Prefix size", prefix_size);
  auto usage_line = field(storage, 0, 1, "Disk usage", usage, 2);
  usage.set_hexpand(false);
  disk.set_hexpand(true);
  disk.set_valign(Gtk::Align::CENTER);
  disk.set_overflow(Gtk::Overflow::HIDDEN);
  // Disk utilisation is a measurement, not a severity scale.
  for (auto offset : {GTK_LEVEL_BAR_OFFSET_LOW, GTK_LEVEL_BAR_OFFSET_HIGH, GTK_LEVEL_BAR_OFFSET_FULL})
    disk.remove_offset_value(offset);
  disk.add_css_class("wg-disk");
  usage_line->append(disk);

  auto graphics = card(bottom_cards, "audio-volume-high", "Graphics & audio");
  field(graphics, 0, 0, "DXVK", dxvk);
  field(graphics, 1, 0, "VKD3D", vkd3d);
  field(graphics, 0, 1, "Virtual desktop", virtual_desktop_label);
  field(graphics, 1, 1, "Audio driver", audio_driver_label);
}

void MainWindow::adapt_dashboard(int width)
{
  const bool stack = width < 490;
  hero.set_orientation(width < 545 ? Gtk::Orientation::VERTICAL : Gtk::Orientation::HORIZONTAL);
  for (auto cards : {&top_cards, &bottom_cards})
    cards->set_orientation(stack ? Gtk::Orientation::VERTICAL : Gtk::Orientation::HORIZONTAL);
  const bool show_runner = width > 635 || width < 545;
  runner_subtitle.set_visible(show_runner);
  machine_header.set_size_request(show_runner ? 230 : 175, -1);
  const int margin = stack ? 10 : 16;
  // Measure each button independently so the row can expand again after stacking.
  int required = 0;
  for (auto button = tools.get_first_child(); button; button = button->get_next_sibling())
  {
    Gtk::Requisition minimum, natural;
    button->get_preferred_size(minimum, natural);
    required += natural.get_width() + (required ? tools.get_spacing() : 0);
  }
  tools.set_orientation(required > width - 2 * margin ? Gtk::Orientation::VERTICAL : Gtk::Orientation::HORIZONTAL);
  for (auto section : {&hero, &overview})
  {
    section->set_margin_start(margin);
    section->set_margin_end(margin);
  }
  hero.set_margin_top(margin);
  overview.set_margin_bottom(margin);

  // Exclude the current list height so showing a row cannot change its own threshold.
  if (history.size() <= 2 || !recent_section.get_visible())
    return;
  auto height = [width](Gtk::Widget& widget)
  {
    int minimum, natural, min_baseline, natural_baseline;
    widget.measure(Gtk::Orientation::VERTICAL, width, minimum, natural, min_baseline, natural_baseline);
    return natural;
  };
  int remaining = center.get_height() - height(hero) - height(overview) + height(recent);
  int index = 0;
  for (auto row = recent.get_first_child(); row; row = row->get_next_sibling())
  {
    // The launch button remains measurable even when its row is hidden.
    remaining -= height(*row->get_first_child()) + (index > 0 ? 1 : 0);
    row->set_visible(index < 2 || remaining >= 0);
    ++index;
  }
}
