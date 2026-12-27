// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <functional>
#include <gtkmm.h>
#include <utility>

// Choose the layout from the actual allocation, before GTK lays out the children.
class ResponsiveBox : public Gtk::Widget
{
public:
  explicit ResponsiveBox(std::function<void(int)> adapt) : Glib::ObjectBase("WineGuiResponsiveBox"), adapt_(std::move(adapt))
  {
    content.set_parent(*this);
  }

  ~ResponsiveBox() override
  {
    content.unparent();
  }

  Gtk::Box content{Gtk::Orientation::VERTICAL};

private:
  Gtk::SizeRequestMode get_request_mode_vfunc() const override
  {
    return content.get_request_mode();
  }

  void measure_vfunc(Gtk::Orientation axis, int for_size, int& minimum, int& natural, int& minimum_baseline, int& natural_baseline) const override
  {
    content.measure(axis, for_size, minimum, natural, minimum_baseline, natural_baseline);
  }

  void size_allocate_vfunc(int width, int height, int baseline) override
  {
    adapt_(width);
    content.size_allocate(Gtk::Allocation(0, 0, width, height), baseline);
  }

  std::function<void(int)> adapt_;
};
