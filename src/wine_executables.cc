/**
 * Copyright (c) 2026 WineGUI
 *
 * \file    wine_executables.cc
 * \brief   Select matching Wine loaders and servers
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
#include "helper.h"
#include <filesystem>
#include <glibmm/miscutils.h>
#include <stdexcept>
#include <unistd.h>

namespace
{
  namespace fs = std::filesystem;
  using Bit = BottleTypes::Bit;

  bool executable(const fs::path& path)
  {
    std::error_code error;
    return fs::is_regular_file(path, error) && access(path.c_str(), X_OK) == 0;
  }

  // Check the alternatives target as well as the public name. A different Wine
  // earlier on PATH must never inherit the distribution's private server.
  bool stable_launcher(const fs::path& path)
  {
    std::error_code error;
    return executable(path) && fs::canonical(path, error) == path.string() + "-stable";
  }
}

Helper::WineExecutables Helper::resolve_wine(bool prefer_wine64, const string& wine_bin_path, std::optional<Bit> bit)
{
  // A selected runner supplies its own loader and server, regardless of PATH.
  if (!wine_bin_path.empty())
  {
    const auto loader = get_wine_executable_location(prefer_wine64, wine_bin_path);
    if (!executable(loader))
      throw std::runtime_error("Could not execute the selected Wine installation: " + loader +
                               "\nReinstall this runner or select another Wine installation.");

    return {fs::absolute(loader), fs::absolute(get_wineserver_executable_location(wine_bin_path))};
  }

  auto loader = Glib::find_program_in_path("wine");
  if (loader.empty())
    loader = Glib::find_program_in_path("wine64");

  if (loader.empty())
    throw std::runtime_error("Could not find Wine. Install Wine or select another runner.");

  // Follow PATH aliases through alternatives only for the distribution layout.
  // An unrelated launcher keeps its own public siblings.
  const auto target = fs::canonical(loader);
  const auto bin = target.parent_path();
  const auto lib = bin.parent_path() / "lib";
  const auto win32 = lib / "i386-linux-gnu/wine";
  const auto win64 = lib / "x86_64-linux-gnu/wine";

  // Debian 10.0~repack-12 split the loaders and removed the public server.
  // Later packages restore the server but still default to the 64-bit loader.
  // TODO (#67) Retire each workaround once all supported packages pass its compatibility checks.
  if ((target.filename() == "wine-stable" || target.filename() == "wine64-stable") &&
      (stable_launcher(bin / "wine64") || stable_launcher(bin / "wine32")) && (executable(win64 / "wine") || executable(win32 / "wine")))
  {
    // When the machine architecture is unknown, prefer the 64-bit launcher when available.
    const bool use32 = bit == Bit::win32 || (!bit && !stable_launcher(bin / "wine64"));
    const auto launcher = bin / (use32 ? "wine32" : "wine64");
    const auto directory = use32 ? win32 : win64;

    if (!stable_launcher(launcher) || !executable(directory / "wine"))
    {
      if (use32)
        throw std::runtime_error("This 32-bit machine requires native Wine32. On Ubuntu or Debian x86-64, install wine32:i386.");
      throw std::runtime_error("This 64-bit machine requires Wine64. Install wine64 or select another runner.");
    }

    // Prefer the public server. Older packages keep it beside the architecture-specific loader.
    const auto server = bin / "wineserver";
    const auto selected_server = executable(server) ? server : directory / "wineserver";
    if (!executable(selected_server))
      throw std::runtime_error("Missing or non-executable wineserver: " + selected_server.string() + "\nRepair the matching Wine package.");

    return {launcher, selected_server, directory / "wine"};
  }

  // For other installations, look beside the launcher found on PATH, even if it is a symlink.
  const auto public_bin = fs::absolute(loader).parent_path();
  const auto server = public_bin / "wineserver";

  if (prefer_wine64 && bit != Bit::win32 && executable(public_bin / "wine64"))
    loader = (public_bin / "wine64").string();

  if (!executable(server))
    throw std::runtime_error("Could not find an executable wineserver alongside " + loader + ".\nRepair Wine or select another runner.");

  return {fs::absolute(loader), server};
}
