/**
 * Copyright (c) 2026 WineGUI
 *
 * \file    overflow_toolbar.cc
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
#include "overflow_toolbar.h"
#include <algorithm>
#include <numeric>

namespace
{
  int extent(const Gtk::Widget& widget, Gtk::Orientation axis)
  {
    int minimum, natural, min_baseline, natural_baseline;
    widget.measure(axis, -1, minimum, natural, min_baseline, natural_baseline);
    return natural;
  }
}

OverflowToolbar::OverflowToolbar() : Glib::ObjectBase("WineGuiOverflowToolbar"), Gtk::Widget()
{
  set_layout_manager({});
  set_overflow(Gtk::Overflow::HIDDEN);
  set_valign(Gtk::Align::CENTER);

  more_.set_icon_name("view-more-symbolic");
  more_.set_tooltip_text("More machine actions");
  more_.set_valign(Gtk::Align::CENTER);
  popover_.set_child(menu_);
  more_.set_popover(popover_);
  more_.set_parent(*this);

  // Managed widgets are disposed by GTK before their C++ destructor runs.
  destroy_connection_ = signal_destroy().connect(sigc::mem_fun(*this, &OverflowToolbar::unparent_children), false);
}

OverflowToolbar::~OverflowToolbar()
{
  unparent_children();
}

void OverflowToolbar::unparent_children()
{
  // Whichever runs first (GTK disposal or C++ destruction) owns cleanup.
  if (!destroy_connection_.connected())
    return;

  destroy_connection_.disconnect();
  while (auto child = get_first_child())
    child->unparent();
}

ToolbarButtonContent::ToolbarButtonContent(const Glib::ustring& label, const Glib::ustring& icon) : Gtk::Box(Gtk::Orientation::HORIZONTAL, 5)
{
  image_.set_from_icon_name(icon);
  append(image_);
  append(*Gtk::make_managed<Gtk::Label>(label));
}

void ToolbarButtonContent::set_large(bool large)
{
  set_orientation(large ? Gtk::Orientation::VERTICAL : Gtk::Orientation::HORIZONTAL);
  set_spacing(large ? 4 : 5);
  image_.set_pixel_size(large ? 22 : -1);
}

class OverflowToolbar::LabelledButton : public Gtk::Button
{
public:
  LabelledButton(const Glib::ustring& label, const Glib::ustring& icon, const Glib::ustring& action, const Glib::ustring& tooltip)
      : content_(label, icon)
  {
    set_action_name(action);
    set_tooltip_text(tooltip);
    set_child(content_);
  }

  void set_large(bool large)
  {
    content_.set_large(large);
  }

private:
  ToolbarButtonContent content_;
};

Gtk::Button*
OverflowToolbar::make_button(const Glib::ustring& label, const Glib::ustring& icon, const Glib::ustring& action, const Glib::ustring& tooltip)
{
  return Gtk::make_managed<LabelledButton>(label, icon, action, tooltip);
}

void OverflowToolbar::set_large_buttons(bool large)
{
  if (large_buttons_ == large)
    return;

  large_buttons_ = large;
  more_.set_has_frame(large);
  for (const auto& command : commands_)
    command.full->set_large(large);
  queue_resize();
}

void OverflowToolbar::set_left_aligned(bool left_aligned)
{
  if (left_aligned_ == left_aligned)
    return;

  left_aligned_ = left_aligned;
  queue_allocate();
}

void OverflowToolbar::add_button(
    const Glib::ustring& label, const Glib::ustring& icon, const Glib::ustring& action, unsigned priority, const Glib::ustring& tooltip)
{
  auto compact = Gtk::make_managed<Gtk::Button>();
  compact->set_has_frame(false);
  compact->set_action_name(action);
  compact->set_icon_name(icon);
  compact->set_tooltip_text(tooltip);

  auto full = Gtk::make_managed<LabelledButton>(label, icon, action, tooltip);
  full->set_has_frame(false);
  full->set_large(large_buttons_);

  Command command{full, compact, make_button(label, icon, action, tooltip), priority, separators_.size()};
  command.full->insert_before(*this, more_);
  command.compact->insert_before(*this, more_);

  command.menu_item->add_css_class("flat");
  command.menu_item->get_child()->set_halign(Gtk::Align::START);
  command.menu_item->signal_clicked().connect([this]() { popover_.popdown(); });
  menu_.append(*command.menu_item);

  // Only the fit calculation uses priority order. GTK keeps the widget and tab order.
  commands_.push_back(command);
  std::ranges::stable_sort(commands_, {}, &Command::priority);
}

void OverflowToolbar::add_separator()
{
  auto separator = Gtk::make_managed<Gtk::Separator>(Gtk::Orientation::VERTICAL);
  separator->insert_before(*this, more_);
  separators_.push_back(separator);
}

Gtk::SizeRequestMode OverflowToolbar::get_request_mode_vfunc() const
{
  return Gtk::SizeRequestMode::CONSTANT_SIZE;
}

void OverflowToolbar::measure_vfunc(Gtk::Orientation axis, int, int& minimum, int& natural, int& minimum_baseline, int& natural_baseline) const
{
  minimum_baseline = natural_baseline = -1;
  minimum = extent(more_, axis);

  if (axis == Gtk::Orientation::HORIZONTAL)
  {
    const int buttons =
        std::accumulate(commands_.begin(), commands_.end(), 0, [axis](int sum, const Command& command) { return sum + extent(*command.full, axis); });
    const int dividers = std::accumulate(separators_.begin(), separators_.end(), 0,
                                         [axis](int sum, const Gtk::Separator* separator) { return sum + extent(*separator, axis); });
    const int gaps = std::max(0, static_cast<int>(commands_.size() + separators_.size()) - 1);
    natural = buttons + dividers + gaps * spacing();
    natural = std::max(minimum, natural);
  }
  else
  {
    for (const auto& command : commands_)
      minimum = std::max({minimum, extent(*command.full, axis), extent(*command.compact, axis)});
    natural = minimum;
  }
}

void OverflowToolbar::size_allocate_vfunc(int width, int height, int baseline)
{
  const auto horizontal = Gtk::Orientation::HORIZONTAL;
  const int menu_width = extent(more_, horizontal);
  const int gap = spacing();
  const int divider_width = separators_.empty() ? 0 : gap + extent(*separators_.front(), horizontal);
  std::vector<bool> visible_groups(separators_.size() + 1);

  // Stacked icons keep their labels. In compact mode only the launch label is essential.
  size_t visible = 0;
  int used = 0;
  for (const auto& command : commands_)
  {
    auto button = (large_buttons_ || visible == 0) ? command.full : command.compact;
    int next = used + (visible ? gap : 0) + extent(*button, horizontal);

    // Priority order can bring a group on screen before the groups to its left.
    if (visible && !visible_groups[command.group])
      next += divider_width;

    // Reserve space for More unless this button would bring every action on screen.
    const int reserve = visible + 1 < commands_.size() ? gap + menu_width : 0;
    if (next + reserve > width)
      break;

    used = next;
    visible_groups[command.group] = true;
    ++visible;
  }

  const bool overflow = visible < commands_.size();
  if (overflow)
    used += menu_width + (visible ? gap : 0);

  // Spend remaining space on text in the same priority order as the actions.
  size_t labelled = large_buttons_ ? visible : std::min<size_t>(visible, 1);
  while (labelled < visible)
  {
    const auto& command = commands_[labelled];
    int extra = extent(*command.full, horizontal) - extent(*command.compact, horizontal);
    if (used + extra > width)
      break;

    used += extra;
    ++labelled;
  }

  // Show each action in exactly one place, using the priority cutoffs above.
  for (size_t i = 0; i < commands_.size(); ++i)
  {
    const auto& command = commands_[i];
    command.full->set_child_visible(i < labelled);
    command.compact->set_child_visible(i >= labelled && i < visible);
    command.menu_item->set_visible(i >= visible);
  }

  more_.set_child_visible(overflow);

  // Skip empty groups. A divider is needed only if an earlier group is visible.
  bool previous_group = visible_groups.front();
  for (size_t group = 1; group < visible_groups.size(); ++group)
  {
    separators_[group - 1]->set_child_visible(previous_group && visible_groups[group]);
    previous_group = previous_group || visible_groups[group];
  }

  // Allocate in widget order to keep the visual order consistent with keyboard navigation.
  int x = left_aligned_ ? 0 : width - used;
  for (auto button = get_first_child(); button; button = button->get_next_sibling())
  {
    if (!button->get_child_visible())
      continue;

    const int size = extent(*button, horizontal);
    Gtk::Allocation allocation(x, 0, size, height);
    button->size_allocate(allocation, baseline);
    x += size + gap;
  }
}
