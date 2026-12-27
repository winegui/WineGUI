/**
 * Copyright (c) 2019-2025 WineGUI
 *
 * \file    bottle_item.cc
 * \brief   Wine bottle item class
 * \author  Melroy van den Berg <melroy@melroy.org>
 * \note https://github.com/pirobtumen/Remember/blob/master/src/gui/taskitem.cpp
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
#include "bottle_item.h"
#include <glibmm/miscutils.h>

#include "helper.h"
#include "wine_defaults.h"

/**
 * \brief Default Constructor
 */
BottleItem::BottleItem()
{
  // Gui will be created during the copy constructor called by GTK
}

/**
 * \brief Copy constructor, used by GTK
 */
BottleItem::BottleItem(const BottleItem& bottle_item) : BottleItem()
{
  if (this != &bottle_item)
  {
    name_ = bottle_item.name();
    folder_name_ = bottle_item.folder_name();
    wine_bin_path_ = bottle_item.wine_bin_path();
    description_ = bottle_item.description();
    is_status_ok_ = bottle_item.status();
    win_ = bottle_item.windows();
    bit_ = bottle_item.bit();
    wine_version_ = bottle_item.wine_version();
    is_wine64_bit_ = bottle_item.is_wine64_bit();
    use_wine64_ = bottle_item.use_wine64();
    cpu_core_limit_ = bottle_item.cpu_core_limit();
    wine_location_ = bottle_item.wine_location();
    wine_c_drive_ = bottle_item.wine_c_drive();
    wine_last_changed_ = bottle_item.wine_last_changed();
    audio_driver_ = bottle_item.audio_driver();
    virtual_desktop_ = bottle_item.virtual_desktop();
    is_debug_logging_ = bottle_item.is_debug_logging();
    debug_log_level_ = bottle_item.debug_log_level();
    env_vars_ = bottle_item.env_vars();
    app_list_ = bottle_item.app_list();
    library = bottle_item.library;
    config_error = bottle_item.config_error;
  }

  CreateUI();
}

/**
 * \brief Construct a new Wine Bottle Item with limited inputs
 */
BottleItem::BottleItem(Glib::ustring& name,
                       Glib::ustring& folder_name,
                       Glib::ustring& wine_bin_path,
                       Glib::ustring& wine_version,
                       bool is_wine64_bit,
                       Glib::ustring& wine_location,
                       Glib::ustring& wine_c_drive,
                       Glib::ustring& wine_last_changed)
    : name_(name),
      folder_name_(folder_name),
      wine_bin_path_(wine_bin_path),
      description_(""),
      is_status_ok_(true),
      win_(WineDefaults::WindowsOs),
      bit_(BottleTypes::Bit::win32),
      wine_version_(wine_version),
      is_wine64_bit_(is_wine64_bit),
      use_wine64_(false),
      cpu_core_limit_(0),
      wine_location_(wine_location),
      wine_c_drive_(wine_c_drive),
      wine_last_changed_(wine_last_changed),
      audio_driver_(WineDefaults::AudioDriver),
      virtual_desktop_(""),
      is_debug_logging_(false),
      debug_log_level_(1) {
        // Gui will be created during the copy constructor called by Gtk
      };

/**
 * \brief Construct a new Wine Bottle Item
 */
BottleItem::BottleItem(Glib::ustring& name,
                       Glib::ustring& folder_name,
                       Glib::ustring& wine_bin_path,
                       Glib::ustring& description,
                       bool status,
                       BottleTypes::Windows win,
                       BottleTypes::Bit bit,
                       Glib::ustring& wine_version,
                       bool is_wine64_bit,
                       Glib::ustring& wine_location,
                       Glib::ustring& wine_c_drive,
                       Glib::ustring& wine_last_changed,
                       BottleTypes::AudioDriver audio_driver,
                       Glib::ustring& virtual_desktop,
                       bool is_debug_logging,
                       int debug_log_level,
                       bool use_wine64,
                       int cpu_core_limit,
                       std::vector<std::pair<std::string, std::string>>& env_vars,
                       std::map<int, ApplicationData>& app_list)
    : name_(name),
      folder_name_(folder_name),
      wine_bin_path_(wine_bin_path),
      description_(description),
      is_status_ok_(status),
      win_(win),
      bit_(bit),
      wine_version_(wine_version),
      is_wine64_bit_(is_wine64_bit),
      use_wine64_(use_wine64),
      cpu_core_limit_(cpu_core_limit),
      wine_location_(wine_location),
      wine_c_drive_(wine_c_drive),
      wine_last_changed_(wine_last_changed),
      audio_driver_(audio_driver),
      virtual_desktop_(virtual_desktop),
      is_debug_logging_(is_debug_logging),
      debug_log_level_(debug_log_level),
      env_vars_(env_vars),
      app_list_(app_list) {
        // Gui will be created during the copy constructor called by Gtk
      };

void BottleItem::CreateUI()
{
  // To lower case
  std::string windows_str = BottleItem::str_tolower(BottleTypes::to_string(this->windows()));
  // Remove spaces
  windows_str.erase(std::remove_if(std::begin(windows_str), std::end(windows_str), [l = std::locale{}](auto ch) { return std::isspace(ch, l); }),
                    end(windows_str));
  Glib::ustring bit_str = BottleTypes::to_string(this->bit());
  if (windows_str.starts_with("windows"))
    windows_str.erase(0, 7);
  Glib::ustring filename_str = windows() == BottleTypes::Windows::Unknown ? "unknown.svg" : windows_str + ".svg";
  Glib::ustring name_str = this->name();
  Glib::ustring folder_name_str = this->folder_name();
  Glib::ustring name_label_text = (!name_str.empty()) ? name_str : folder_name_str; // Fallback to folder name
  logo_path_ = Helper::get_image_location("windows/" + filename_str);
  image.set(logo_path_);
  image.set_pixel_size(28);
  name_label.add_css_class("wg-name");
  name_label.set_text(name_label_text);
  name_label.set_tooltip_text(name_label_text);
  system_label.set_text(BottleTypes::to_string(windows()) + " (" + bit_str + ")");
  for (auto label : {&name_label, &system_label})
  {
    label->set_xalign(0);
    label->set_hexpand(true);
    label->set_ellipsize(Pango::EllipsizeMode::END);
  }
  system_label.add_css_class("wg-secondary");
  if (!config_error.empty())
    problem_ = config_error;
  else if (!status())
    problem_ = "Required prefix files are missing or unreadable. Check the prefix folder.";
  else if (wine_version_ == "?" || wine_version_.empty())
  {
    const bool missing = !Helper::is_geproton_runner(wine_bin_path_) &&
                         Glib::find_program_in_path(Helper::get_wine_executable_location(use_wine64_, wine_bin_path_)).empty();
    problem_ = missing ? "Wine executable missing or not executable. Choose a runner in Edit Machine."
                       : "Wine could not be verified. Check the runner in Edit Machine.";
  }
  else
  {
    try
    {
      Helper::build_runner_environment(use_wine64_, wine_bin_path_);
    }
    catch (const std::runtime_error& error)
    {
      problem_ = error.what();
    }
  }
  update_state(false);
  grid.set_column_spacing(7);
  grid.set_row_spacing(2);
  grid.set_margin(7);
  grid.attach(image, 0, 0, 1, 2);
  grid.attach(name_label, 1, 0);
  grid.attach(status_stack, 2, 0);
  grid.attach(system_label, 1, 1, 2, 1);
  set_child(grid);
}

/**
 * \brief String to lower string helper method
 * \param[in] string that needs lower case
 * \return lower case string
 */
std::string BottleItem::str_tolower(std::string s)
{
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
  return s;
}

void BottleItem::update_state(bool running)
{
  status_stack.update(broken(), running);
}
