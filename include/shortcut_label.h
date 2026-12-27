/**
 * Copyright (c) 2026 WineGUI
 *
 * \file    shortcut_label.h
 * \brief Shared shortcut list label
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
#include <glibmm/markup.h>
#include <gtkmm/label.h>

// Keep the full shortcut text readable beside the row actions, even for long paths.
inline Gtk::Label& make_shortcut_label(const ApplicationData& app)
{
  auto* label = Gtk::make_managed<Gtk::Label>();
  Glib::ustring markup = "<b>" + Glib::Markup::escape_text(app.name) + "</b>";
  if (!app.description.empty())
    markup += "\n<small>" + Glib::Markup::escape_text(app.description) + "</small>";
  label->set_markup(markup);
  label->set_xalign(0);
  label->set_hexpand(true);
  label->set_wrap(true);
  label->set_wrap_mode(Pango::WrapMode::WORD_CHAR);
  return *label;
}
