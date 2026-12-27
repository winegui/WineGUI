/**
 * Copyright (c) 2026 WineGUI
 *
 * \file    overflow_toolbar.h
 * \brief   Horizontal toolbar widget that moves non-fitting buttons into an overflow menu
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

#include <gtkmm.h>
#include <vector>

/** Shared icon and label layout for machine actions and the Applications menu button. */
class ToolbarButtonContent : public Gtk::Box
{
public:
  ToolbarButtonContent(const Glib::ustring& label, const Glib::ustring& icon);
  void set_large(bool large);

private:
  Gtk::Image image_;
};

/** Machine actions in insertion order. Use the actual GTK requisitions to
 * fit labels, then icons, then move the trailing actions into the popover. */
class OverflowToolbar : public Gtk::Widget
{
public:
  OverflowToolbar();
  ~OverflowToolbar() override;
  void set_large_buttons(bool large);
  void set_left_aligned(bool left_aligned);

  static Gtk::Button* make_button(const Glib::ustring& label, const Glib::ustring& icon, const Glib::ustring& action, const Glib::ustring& tooltip);
  /// Lower priority numbers keep their labels and stay on the toolbar longer.
  void
  add_button(const Glib::ustring& label, const Glib::ustring& icon, const Glib::ustring& action, unsigned priority, const Glib::ustring& tooltip);
  void add_separator();

protected:
  Gtk::SizeRequestMode get_request_mode_vfunc() const override;
  void
  measure_vfunc(Gtk::Orientation orientation, int for_size, int& minimum, int& natural, int& minimum_baseline, int& natural_baseline) const override;
  void size_allocate_vfunc(int width, int height, int baseline) override;

private:
  void unparent_children();

  class LabelledButton;
  struct Command
  {
    LabelledButton* full;
    Gtk::Button* compact;
    Gtk::Button* menu_item;
    unsigned priority;
    size_t group;
  };
  bool large_buttons_ = true;
  bool left_aligned_ = false;
  std::vector<Command> commands_;
  std::vector<Gtk::Separator*> separators_;
  sigc::connection destroy_connection_;
  Gtk::MenuButton more_;
  Gtk::Popover popover_;
  Gtk::Box menu_{Gtk::Orientation::VERTICAL};
  int spacing() const
  {
    return large_buttons_ ? 2 : 6;
  }
};
