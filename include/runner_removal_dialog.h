// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "dialog_window.h"
#include <vector>

class RunnerRemovalDialog : public DialogWindow
{
public:
  RunnerRemovalDialog(Gtk::Window& parent, const std::string& runner, const std::vector<std::string>& names)
      : DialogWindow(parent, DialogType::QUESTION)
  {
    set_destructive_action("Remove Runner");
    Glib::ustring message = "Remove <b>" + Glib::Markup::escape_text(runner) + "</b>?\n\n";
    if (names.empty())
    {
      set_message(message + "No machines are using this runner.", true);
      return;
    }

    icon.set_from_icon_name("dialog-warning");
    if (names.size() == 1)
    {
      set_message(message + "This runner is used by <b>" + Glib::Markup::escape_text(names.front()) +
                      "</b>.\n\nThis machine will stop working until you select another runner in Edit Machine.",
                  true);
      return;
    }

    set_message(message + "This runner is used by <b>" + std::to_string(names.size()) + " machines</b>:", true);
    auto* list = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 4);
    for (const auto& name : names)
    {
      auto* row = Gtk::make_managed<Gtk::Label>();
      row->set_markup("•  <b>" + Glib::Markup::escape_text(name) + "</b>");
      row->set_xalign(0);
      row->set_ellipsize(Pango::EllipsizeMode::END);
      row->set_tooltip_text(name);
      row->set_margin_end(12);
      list->append(*row);
    }

    auto* scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll->set_child(*list);
    scroll->set_margin_start(60);
    scroll->set_propagate_natural_height(true);
    int minimum, height, min_baseline, baseline;
    list->get_first_child()->measure(Gtk::Orientation::VERTICAL, -1, minimum, height, min_baseline, baseline);
    scroll->set_max_content_height(5 * height + 4 * list->get_spacing());
    vbox.insert_child_after(*scroll, hbox_icon_and_text);

    auto* warning = Gtk::make_managed<Gtk::Label>("These machines will stop working until you select another runner in Edit Machine.");
    warning->set_wrap(true);
    warning->set_xalign(0);
    warning->set_margin_start(60);
    vbox.insert_child_after(*warning, *scroll);
  }
};
