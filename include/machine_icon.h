// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "bottle_config_file.h"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glibmm/bytes.h>
#include <glibmm/fileutils.h>
#include <optional>
#include <string_view>

namespace MachineIcon
{
  // No edit leaves the file untouched. An empty value explicitly resets the icon.
  using Change = std::optional<std::string>;

  inline std::filesystem::path path(const std::string& prefix)
  {
    return std::filesystem::path(prefix) / ".winegui-icon.png";
  }

  inline constexpr int max_dimension = 256;
  inline constexpr std::size_t max_bytes = 512 * 1024;

  // Check the PNG signature and IHDR on the same bounded snapshot passed to GTK.
  inline Glib::RefPtr<Glib::Bytes> load(const std::string& prefix)
  {
    const auto file = path(prefix);
    std::error_code error;
    if (prefix.empty() || !std::filesystem::is_regular_file(std::filesystem::symlink_status(file, error)))
      return {};
    const auto size = std::filesystem::file_size(file, error);
    if (error || size < 33 || size > max_bytes)
      return {};
    std::ifstream input(file, std::ios::binary);
    std::string data(size, '\0');
    constexpr std::string_view header("\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16);
    if (!input.read(data.data(), data.size()) || !data.starts_with(header))
      return {};
    for (const auto offset : {16, 20})
    {
      guint32 dimension;
      std::memcpy(&dimension, data.data() + offset, sizeof(dimension));
      if (dimension == 0 || GUINT32_FROM_BE(dimension) > max_dimension)
        return {};
    }
    return Glib::Bytes::create(data.data(), data.size());
  }

  inline void save(const MachineIdentity& target, const Change& change)
  {
    if (!change)
      return;
    if (!BottleConfigFile::matches_machine(target))
      throw std::runtime_error("The machine changed before its icon could be saved.");
    const auto file = path(target.prefix);
    const auto status = std::filesystem::symlink_status(file);
    if (std::filesystem::exists(status) && !std::filesystem::is_regular_file(status))
      throw std::runtime_error("The machine icon path is not a regular file.");
    if (change->empty())
    {
      std::filesystem::remove(file);
      return;
    }
    try
    {
      Glib::file_set_contents(file.string(), *change);
    }
    catch (const Glib::Error& error)
    {
      throw std::runtime_error(error.what());
    }
  }
}
