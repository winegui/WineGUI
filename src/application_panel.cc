/**
 * Copyright (c) 2019-2025 WineGUI
 *
 * \file    application_panel.cc
 * \brief   Application groups, launchers and shortcut actions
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
#include "bottle_config_file.h"
#include "main_window.h"
#include <algorithm>

namespace
{
  void clear_box(Gtk::Box& box)
  {
    while (auto child = box.get_first_child())
      box.remove(*child);
  }

  Gtk::Label& row_label(Gtk::Box& parent, const Glib::ustring& text)
  {
    auto label = Gtk::make_managed<Gtk::Label>(text);
    label->set_ellipsize(Pango::EllipsizeMode::END);
    label->set_xalign(0);
    label->set_hexpand(true);
    parent.append(*label);
    return *label;
  }
}

bool MainWindow::check_runner(RunnerAction action)
{
  const auto* machine = selected_machine();
  if (!machine)
    return false;
  if (!machine->broken())
    return true;
  show_runner_error(*machine, machine->problem(), action);
  return false;
}

void MainWindow::show_runner_error(const BottleItem& machine, const Glib::ustring& reason, RunnerAction action)
{
  if (compact)
    drawer_panel.popdown();

  Glib::ustring detail = reason;
  if (machine.status() && machine.bit() == BottleTypes::Bit::win32)
  {
    if (machine.wine_bin_path().empty())
      detail += "\n\nThis machine requires 32-bit Wine support. If it is missing, install it with your system package manager.";
    else
      detail += "\n\nCheck that the selected Wine runner supports 32-bit prefixes.";
  }
  if (machine.is_debug_logging() && general_config_data_.enable_logging_stderr && !machine.broken())
    detail += "\n\nSelect Open Log to check Wine’s error output.";

  const auto message = action == RunnerAction::Shortcut ? "Could not create a shortcut for " : "Could not launch an application in ";
  auto dialog = Gtk::AlertDialog::create(message + name_label.get_text());
  dialog->set_detail(detail);
  dialog->set_buttons({"Close", "Choose runner"});
  dialog->set_cancel_button(0);
  dialog->set_default_button(0);
  dialog->choose(*this, sigc::track_object(
                            [this, dialog, prefix = machine.wine_location()](const Glib::RefPtr<Gio::AsyncResult>& result)
                            {
                              try
                              {
                                const auto response = dialog->choose_finish(result);
                                if (response == 1 && selected_machine() && selected_machine()->wine_location() == prefix)
                                  show_edit_window.emit();
                              }
                              catch (const Glib::Error& error)
                              {
                                std::cerr << error.what() << std::endl;
                              }
                            },
                            *this));
}

// Worker completion can arrive after selection, history settings or window lifetime changed.
std::function<void(const string&)> MainWindow::launch_callback(const BottleItem& machine, const string& key)
{
  std::shared_ptr<PendingLaunch> request;
  if (general_config_data_.remember_recent_apps && !history_path.empty() && !key.empty())
  {
    std::erase_if(pending_history, [](const auto& pending) { return pending.expired(); });
    request = std::make_shared<PendingLaunch>(history_path, key, static_cast<double>(g_get_real_time()) / G_USEC_PER_SEC);
    pending_history.push_back(request);
  }
  return [this, window = std::weak_ptr<int>(launch_lifetime), request, prefix = machine.wine_location().raw(),
          name = machine.name().raw()](const string& error)
  {
    if (error.empty() && !request)
      return;
    Glib::signal_idle().connect_once(
        [this, window, request, prefix, name, error]()
        {
          if (window.expired())
            return;
          // Only the UI thread touches pending history. Removing an entry cancels
          // its earlier requests without suppressing any launch errors.
          const bool remember = request && std::erase_if(pending_history, [&](const auto& pending) { return pending.lock() == request; });
          if (!error.empty())
          {
            const auto* current = selected_machine();
            if (current && current->wine_location().raw() == prefix)
              show_runner_error(*current, error, RunnerAction::Launch);
            else
              show_error_message("Could not launch an application in " + name + ".\n" + error);
          }
          else if (remember)
            record_launch(request->path, request->key, request->started);
        });
  };
}

void MainWindow::launch(const Entry& item)
{
  if (compact)
    drawer_panel.popdown();
  if (!check_runner(RunnerAction::Launch))
    return;
  if (item.group == "File")
  {
    if (!Glib::file_test(item.data.command, Glib::FileTest::IS_REGULAR))
    {
      show_warning_message("This file is unavailable. You can remove it from Recently launched.");
      return;
    }
    run_executable.emit(item.data.command, item.key.starts_with("msi:"));
  }
  else if (!item.data.command.empty())
    run_program.emit(item.data.command, item.key);
}

Gtk::Widget& MainWindow::app_row(const Entry& item, bool is_recent)
{
  auto row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 3);
  row->add_css_class("wg-app");
  auto run = Gtk::make_managed<Gtk::Button>();
  run->add_css_class("flat");
  auto body = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
  auto image = Gtk::make_managed<Gtk::Image>();
  if (item.icon)
    image->set(item.icon);
  else
    image->set_from_icon_name("application-x-executable-symbolic");
  image->set_pixel_size(26);
  body->append(*image);
  auto text = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 1);
  body->append(*text);
  row_label(*text, item.data.name).add_css_class("wg-name");
  if (!item.data.description.empty())
  {
    auto& detail = row_label(*text, item.data.description);
    detail.add_css_class("dim-label");
  }
  if (is_recent)
  {
    if (launch_times.contains(item.key))
    {
      auto time = Glib::DateTime::create_now_local(static_cast<gint64>(launch_times.at(item.key)));
      if (time)
      {
        auto label = Gtk::make_managed<Gtk::Label>(time.format("%e %b  %H:%M"));
        label->add_css_class("dim-label");
        body->append(*label);
      }
    }
  }
  run->set_child(*body);
  run->set_tooltip_text(item.data.name);
  run->set_hexpand(true);
  // A launch request on a broken machine explains how to repair it.
  bool runnable = selected_machine() && !item.data.command.empty();
  run->set_sensitive(runnable);
  run->signal_clicked().connect([this, item]() { launch(item); });
  row->append(*run);

  auto menu = Gtk::make_managed<Gtk::MenuButton>();
  menu->set_icon_name("view-more-symbolic");
  menu->add_css_class("flat");
  menu->set_tooltip_text("Actions for " + item.data.name);
  menu->set_valign(Gtk::Align::CENTER);
  add_app_actions(*row, *menu, item, is_recent, runnable);
  return *row;
}

void MainWindow::add_app_actions(Gtk::Box& parent, Gtk::MenuButton& opener, const Entry& item, bool is_recent, bool runnable)
{
  auto menu = &opener;
  auto row = &parent;
  auto pop = Gtk::make_managed<Gtk::Popover>();
  pop->set_halign(Gtk::Align::END);
  auto choices = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL);
  pop->set_child(*choices);
  menu->set_popover(*pop);
  auto option = [choices, pop](const string& icon, const string& title, auto handler)
  {
    auto button = Gtk::make_managed<Gtk::Button>();
    button->add_css_class("flat");
    auto line = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 10);
    auto symbol = Gtk::make_managed<Gtk::Image>();
    symbol->set_from_icon_name(icon + "-symbolic");
    line->append(*symbol);
    line->append(*Gtk::make_managed<Gtk::Label>(title));
    button->set_child(*line);
    button->signal_clicked().connect(
        [handler, pop]()
        {
          pop->popdown();
          handler();
        });
    choices->append(*button);
    return button;
  };
  if (runnable)
    option("media-playback-start", "Run", [this, item]() { launch(item); });
  if (is_recent)
  {
    auto save_and_refresh = [this]()
    {
      save_launch_history();
      // Rebuild after the clicked menu button has finished handling the action.
      redraw = Glib::signal_idle().connect(
          [this]()
          {
            render_recent();
            return false;
          });
    };
    option("list-remove", "Remove from recent",
           [this, key = item.key, save_and_refresh]()
           {
             forget_pending_launches(key);
             launch_times.erase(key);
             std::erase(history, key);
             save_and_refresh();
           });
    option("edit-clear", "Clear history",
           [this, save_and_refresh]()
           {
             forget_pending_launches();
             history.clear();
             launch_times.clear();
             save_and_refresh();
           });
  }
  else if (!item.key.empty())
  {
    const auto* machine = selected_machine();
    const bool pinned = machine && machine->library.favourites.contains(item.key);
    option(pinned ? "non-starred" : "starred", pinned ? "Remove from Favourites" : "Add to Favourites",
           [this, key = item.key, pinned]()
           {
             auto* machine = selected_machine();
             if (!machine)
               return;
             auto library = machine->library;
             if (pinned)
               library.favourites.erase(key);
             else
               library.favourites.insert(key);
             if (!BottleConfigFile::write_favourites(machine->wine_location(), library))
             {
               show_warning_message("Could not save favourites. Check write access to winegui.ini and refresh the machine.");
               return;
             }
             machine->library = std::move(library);
             redraw = Glib::signal_idle().connect(
                 [this]()
                 {
                   render_apps();
                   return false;
                 });
           });
    choices->append(*Gtk::make_managed<Gtk::Separator>());
    if (item.group == "Custom")
    {
      option("document-edit", "Edit shortcut", [this, item]() { edit_shortcut.emit(item.data); });
      option("edit-copy", "Duplicate",
             [this, item]()
             {
               auto copy = item.data;
               copy.name += " copy";
               copy.id.clear();
               edit_shortcut.emit(copy);
             });
    }
    else if (item.group == "Detected")
    {
      option("edit-copy", "Create custom copy", [this, item]() { edit_shortcut.emit(item.data); });
    }
    auto export_app = [this, item](bool desktop)
    {
      if (compact)
        drawer_panel.popdown();
      if (check_runner(RunnerAction::Shortcut))
        export_shortcut.emit(item.data, desktop);
    };
    option("video-display", "Create desktop shortcut", [export_app]() { export_app(true); });
    option("view-app-grid", "Create menu shortcut", [export_app]() { export_app(false); });
    if (item.group == "Custom")
    {
      choices->append(*Gtk::make_managed<Gtk::Separator>());
      option("edit-delete", "Remove shortcut", [this, item]() { remove_shortcut.emit(item.data.id); })->add_css_class("error");
    }
  }
  row->append(*menu);
  auto right = Gtk::GestureClick::create();
  right->set_button(GDK_BUTTON_SECONDARY);
  right->signal_pressed().connect([menu](int, double, double) { menu->popup(); });
  row->add_controller(right);
  auto keys = Gtk::EventControllerKey::create();
  keys->signal_key_pressed().connect(
      [menu](guint key, guint, Gdk::ModifierType mods)
      {
        if (key != GDK_KEY_Menu && !(key == GDK_KEY_F10 && (mods & Gdk::ModifierType::SHIFT_MASK) != Gdk::ModifierType{}))
          return false;
        menu->popup();
        return true;
      },
      false);
  row->add_controller(keys);
}

void MainWindow::render_apps()
{
  app_groups.clear();
  clear_box(groups);
  const auto* machine = selected_machine();
  if (!machine)
    return;
  const auto& favourites = machine->library.favourites;
  for (string group : {"Favourites", "Custom", "Detected", "Wine tools"})
  {
    auto list = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL);
    auto header = Gtk::make_managed<Gtk::Box>();
    groups.append(*header);
    groups.append(*list);
    std::vector<std::pair<Gtk::Widget*, Glib::ustring>> rows;
    for (const auto& item : entries)
    {
      if (group == "Favourites" ? !favourites.contains(item.key) : group != item.group)
        continue;
      auto& row = app_row(item, false);
      list->append(row);
      rows.emplace_back(&row, Glib::ustring(item.data.name + " " + item.data.description).casefold());
    }
    if (rows.empty())
    {
      groups.remove(*header);
      groups.remove(*list);
      continue;
    }
    auto toggle = Gtk::make_managed<Gtk::ToggleButton>();
    toggle->add_css_class("flat");
    toggle->add_css_class("wg-group");
    toggle->set_hexpand(true);
    auto content = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    auto& title = row_label(*content, "");
    title.add_css_class("heading");
    auto arrow = Gtk::make_managed<Gtk::Image>();
    content->append(*arrow);
    toggle->set_child(*content);
    header->append(*toggle);
    if (group == "Custom" && std::ranges::none_of(machine->app_list(), [](const auto& app) { return app.second.id.empty(); }))
    {
      auto select = Gtk::make_managed<Gtk::Button>("Select");
      select->set_tooltip_text("Select shortcuts to remove");
      select->add_css_class("flat");
      select->signal_clicked().connect([this]() { show_remove_app_window.emit(app_list_search_entry.get_text()); });
      header->append(*select);
    }
    auto expand = [list, arrow](bool open)
    {
      list->set_visible(open);
      arrow->set_from_icon_name(open ? "pan-down-symbolic" : "pan-end-symbolic");
    };
    expand(false);
    toggle->signal_toggled().connect([toggle, expand]() { expand(toggle->get_active()); });
    // Expanding search results must not overwrite the user's collapsed groups.
    toggle->signal_clicked().connect(
        [this, toggle, group]()
        {
          if (toggle->get_active())
            collapsed.erase(group);
          else
            collapsed.insert(group);
        });
    app_groups.push_back({group, *header, *toggle, title, std::move(rows)});
  }
  groups.append(no_matches);
  filter_apps();
}

void MainWindow::filter_apps()
{
  const auto search = app_list_search_entry.get_text().casefold();
  bool any = false;
  for (auto& group : app_groups)
  {
    int count = 0;
    for (const auto& [row, text] : group.rows)
    {
      const bool match = search.empty() || text.find(search) != Glib::ustring::npos;
      row->set_visible(match);
      count += match;
    }
    group.header.set_visible(count > 0);
    group.toggle.set_active(count > 0 && (!search.empty() || !collapsed.contains(group.name)));
    group.title.set_text(group.name + "  " + std::to_string(count));
    any |= count > 0;
  }
  no_matches.set_visible(!any);
}

void MainWindow::render_recent()
{
  clear_box(recent);
  if (!general_config_data_.remember_recent_apps)
    return;
  for (size_t i = 0; i < history.size() && i < 5; ++i)
  {
    const auto& key = history[i];
    if (key.starts_with("msi:") || key.starts_with("exe:"))
    {
      auto path = key.substr(4);
      recent.append(app_row({{Glib::path_get_basename(path), "Run Program", path}, {}, "File", key}, true));
    }
    else
    {
      auto found = std::ranges::find(entries, key, &Entry::key);
      if (found != entries.end())
        recent.append(app_row(*found, true));
      else
        recent.append(app_row({{"Unavailable shortcut", "", ""}, {}, "Missing", key}, true));
    }
  }
  if (history.empty())
    row_label(recent, "No recent launches").add_css_class("dim-label");
  center.queue_resize();
}
