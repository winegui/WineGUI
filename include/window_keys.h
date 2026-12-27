/**
 * Copyright (c) 2026 WineGUI
 *
 * \file    window_keys.h
 * \brief Keyboard handling for secondary windows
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

namespace WindowKeys
{
  // Let focused controls (for example an open combo box) consume Escape first.
  inline void on_escape(Gtk::Window& window, const sigc::slot<void()>& action)
  {
    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect(
        [action](guint key, guint, Gdk::ModifierType)
        {
          if (key != GDK_KEY_Escape)
            return false;
          action();
          return true;
        },
        false);
    window.add_controller(keys);
  }

  inline void close_on_escape(Gtk::Window& window)
  {
    on_escape(window, sigc::mem_fun(window, &Gtk::Window::close));
  }
}
