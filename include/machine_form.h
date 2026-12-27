/**
 * Copyright (c) 2026 WineGUI
 *
 * \file    machine_form.h
 * \brief Shared machine form controls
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

#include <gtkmm.h>

namespace MachineForm
{
  inline constexpr auto default_resolution = "1024x768";

  inline void configure_runner(Gtk::ComboBoxText& runner)
  {
    // Long version strings should not determine the minimum window width.
    for (auto* cell : runner.get_cells())
      if (auto* text = dynamic_cast<Gtk::CellRendererText*>(cell))
        text->property_ellipsize() = Pango::EllipsizeMode::END;

    runner.signal_changed().connect([&runner] { runner.set_tooltip_text(runner.get_active_text()); });
  }

  inline void configure_description(Gtk::TextView& description)
  {
    description.set_left_margin(8);
    description.set_right_margin(8);
    description.set_top_margin(6);
    description.set_bottom_margin(6);
    description.set_wrap_mode(Gtk::WrapMode::WORD_CHAR);
  }
}
