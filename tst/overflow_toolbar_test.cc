// SPDX-License-Identifier: AGPL-3.0-or-later
#include "machine_status.h"
#include "overflow_toolbar.h"
#include "responsive_box.h"
#include <algorithm>

static bool layout_before_first_frame()
{
  Gtk::Box cards;
  cards.set_homogeneous(true);
  Gtk::Label first("System"), second("Wine");
  cards.append(first);
  cards.append(second);
  ResponsiveBox pane([&](int width) { cards.set_orientation(width < 490 ? Gtk::Orientation::VERTICAL : Gtk::Orientation::HORIZONTAL); });
  pane.content.append(cards);

  // The very first allocation, and each resize, must position both cards without a timer or another frame.
  for (const int width : {445, 665, 445})
  {
    pane.size_allocate(Gtk::Allocation(0, 0, width, 200), -1);
    const auto position = second.get_allocation();
    if (width < 490 ? position.get_y() == 0 : position.get_x() == 0)
      return false;
  }
  return true;
}

static bool stable_status_sizes()
{
  MachineStatus header{MachineStatus::Placement::Header};
  MachineStatus sidebar{MachineStatus::Placement::Sidebar};
  auto size = [](const MachineStatus& status)
  {
    Gtk::Requisition minimum, natural;
    status.get_preferred_size(minimum, natural);
    return std::pair{natural.get_width(), natural.get_height()};
  };
  const auto header_size = size(header);
  const auto sidebar_size = size(sidebar);
  for (bool broken : {false, true})
  {
    header.update(broken, !broken);
    sidebar.update(broken, !broken);
    if (size(header) != header_size || size(sidebar).second != sidebar_size.second)
      return false;
    if (!broken && size(sidebar).first <= sidebar_size.first)
      return false; // Ready must leave more space for the sidebar name than Running.
  }
  return true;
}

static int toolbar_height(const OverflowToolbar& toolbar)
{
  int minimum, natural, minimum_baseline, natural_baseline;
  toolbar.measure(Gtk::Orientation::VERTICAL, -1, minimum, natural, minimum_baseline, natural_baseline);
  return natural;
}

static bool alignment_round_trip(OverflowToolbar& toolbar)
{
  int minimum, natural, minimum_baseline, natural_baseline;
  toolbar.measure(Gtk::Orientation::HORIZONTAL, -1, minimum, natural, minimum_baseline, natural_baseline);
  const int spare = 200;
  Gtk::Allocation allocation(0, 0, natural + spare, toolbar_height(toolbar));
  auto first_x = [&]()
  {
    toolbar.size_allocate(allocation, -1);
    return toolbar.get_first_child()->get_allocation().get_x();
  };
  const int right = first_x();
  toolbar.set_left_aligned(true);
  const int left = first_x();
  toolbar.set_left_aligned(false);
  return right - left == spare && first_x() == right;
}

static bool correct_tooltip(const Gtk::Button& button)
{
  const auto action = button.get_action_name();
  const auto tooltip = button.get_tooltip_text();
  return (action == "win.edit_bottle" && tooltip == "Edit description") || (action == "win.run" && tooltip == "Run description") ||
         (action == "win.reboot_bottle" && tooltip == "Reboot description");
}

static bool groups_fit(OverflowToolbar& toolbar, bool large)
{
  int minimum, natural, minimum_baseline, natural_baseline;
  toolbar.measure(Gtk::Orientation::HORIZONTAL, -1, minimum, natural, minimum_baseline, natural_baseline);
  const int height = toolbar_height(toolbar);
  bool saw_run_alone = false;
  for (int width = minimum; width <= natural; ++width)
  {
    Gtk::Allocation allocation(0, 0, width, height);
    toolbar.size_allocate(allocation, -1);
    int actions = 0;
    int separators = 0;
    int end = 0;
    bool overflow = false;
    bool run_visible = false;
    for (auto child = toolbar.get_first_child(); child; child = child->get_next_sibling())
    {
      if (!child->get_child_visible())
        continue;
      const auto bounds = child->get_allocation();
      if (bounds.get_x() < end || bounds.get_x() + bounds.get_width() > width)
        return false;
      end = bounds.get_x() + bounds.get_width();
      if (dynamic_cast<Gtk::Separator*>(child))
        ++separators;
      else if (auto menu = dynamic_cast<Gtk::MenuButton*>(child))
      {
        if (menu->get_has_frame() != large)
          return false;
        auto popover = menu->get_popover();
        if (!popover || !popover->get_child())
          return false;
        int hidden = 0;
        for (auto item = popover->get_child()->get_first_child(); item; item = item->get_next_sibling())
        {
          if (!item->get_visible())
            continue;
          auto button = dynamic_cast<Gtk::Button*>(item);
          if (!button || !correct_tooltip(*button))
            return false;
          ++hidden;
        }
        if (actions + hidden != 3)
          return false;
        overflow = true;
      }
      else if (auto button = dynamic_cast<Gtk::Button*>(child))
      {
        if (button->get_has_frame() || !correct_tooltip(*button))
          return false;
        ++actions;
        if (button->get_action_name() == "win.run")
          run_visible = true;
      }
    }
    // Each test group has one action. No separator should border an empty group.
    if ((actions && !run_visible) || separators != std::max(0, actions - 1) || overflow != (actions < 3) || (width == natural && overflow))
      return false;
    saw_run_alone |= actions == 1;
  }
  return saw_run_alone;
}

int main()
{
  if (!gtk_init_check())
    return 77; // No display available.

  auto application = Gtk::Application::create();
  if (!layout_before_first_frame() || !stable_status_sizes())
    return 1;
  Gtk::Box parent;
  // GTK owns the toolbar and disposes it when the parent releases it.
  auto managed = Gtk::make_managed<OverflowToolbar>();
  managed->set_large_buttons(false);
  managed->add_button("Edit", "document-edit-symbolic", "win.edit_bottle", 3, "Edit description");
  parent.append(*managed);
  if (!alignment_round_trip(*managed))
    return 1;
  const int compact_height = toolbar_height(*managed);
  managed->set_large_buttons(true);
  if (!alignment_round_trip(*managed))
    return 1;
  const int large_height = toolbar_height(*managed);
  if (large_height <= compact_height)
    return 1;
  managed->set_large_buttons(false);
  if (toolbar_height(*managed) != compact_height)
    return 1;
  managed->add_separator();
  managed->add_button("Run", "media-playback-start-symbolic", "win.run", 1, "Run description");
  managed->add_separator();
  managed->add_button("Reboot", "system-reboot-symbolic", "win.reboot_bottle", 2, "Reboot description");
  if (!groups_fit(*managed, false))
    return 1;
  managed->set_large_buttons(true);
  if (!groups_fit(*managed, true))
    return 1;
  parent.remove(*managed);

  // In the opposite order, the C++ destructor starts cleanup.
  OverflowToolbar owned;
  owned.add_button("Edit", "document-edit-symbolic", "win.edit_bottle", 1, "Edit description");
  parent.append(owned);
  if (toolbar_height(owned) != large_height)
    return 1;
}
