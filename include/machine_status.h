// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <gtkmm/label.h>
#include <gtkmm/stack.h>

class MachineStatus : public Gtk::Stack
{
public:
  enum class Placement
  {
    Sidebar,
    Header
  };

  explicit MachineStatus(Placement placement)
  {
    // Status symbols can use a taller fallback font. The header also needs
    // a stable width, while the sidebar can give unused space to the name.
    const bool header = placement == Placement::Header;
    set_vhomogeneous(true);
    set_hhomogeneous(header);
    ready_.add_css_class(header ? "idle" : "dim-label");
    running_.add_css_class("success");
    broken_.add_css_class("error");
    for (auto label : {&ready_, &running_, &broken_})
    {
      if (header)
      {
        label->add_css_class("wg-state");
        label->set_halign(Gtk::Align::START);
      }
      else
        label->set_xalign(1);
      add(*label);
    }
  }

  void update(bool broken, bool running)
  {
    auto& next = broken ? broken_ : running ? running_ : ready_;
    if (get_visible_child() != &next)
      set_visible_child(next);
  }

private:
  Gtk::Label ready_{"Ready"};
  Gtk::Label running_{"● Running"};
  Gtk::Label broken_{"⚠ Broken"};
};
