<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="misc/wordmark-dark.svg">
    <img src="misc/wordmark-light.svg" alt="WineGUI" width="400">
  </picture>
</p>

<p align="center">A user-friendly Wine manager for Linux.</p>

<p align="center">
  <a href="https://github.com/winegui/WineGUI/releases"><strong>Download</strong></a> &nbsp;·&nbsp;
  <a href="#features">Features</a> &nbsp;·&nbsp;
  <a href="#contributing">Contributing</a> &nbsp;·&nbsp;
  <a href="https://t.me/winegui">Telegram</a>
</p>

---

WineGUI helps you install and run Windows applications and games on Linux. Create isolated environments, switch Wine versions and install extra components with a few clicks.

<p align="center">
  <img src="misc/winegui_screenshots.gif" alt="WineGUI tour showing the machine overview, configuration and editing, the new machine wizard and appearance preferences">
  <br>
  <a href="misc/screenshots/winegui_screenshot0.png">Light mode</a> &nbsp;·&nbsp;
  <a href="misc/screenshots/winegui_screenshot6.png">Dark mode</a>
</p>

## Download

Download WineGUI from [GitHub](https://github.com/winegui/WineGUI/releases) or [GitLab](https://gitlab.melroy.org/melroy/winegui/-/releases) (Assets → Packages). **All packages require Wine 9 or later on your system.**

- **AppImage** - Run without installation on most Linux distributions.
- **DEB** - Debian, Ubuntu, Linux Mint and derivatives.
- **RPM** - Fedora, RHEL and derivatives.
- **Binary tar.gz** - Manual installation.

<details>
<summary>Run the AppImage</summary>

Run these commands in the directory containing the downloaded AppImage.

```sh
chmod +x WineGUI-*.AppImage
./WineGUI-*.AppImage
```

</details>

<details>
<summary>Install via APT and receive updates</summary>

On supported 64-bit Debian, Ubuntu and derivative releases, run

```sh
curl -fsSL https://raw.githubusercontent.com/winegui/WineGUI/main/scripts/install.sh | sudo bash
```

On Ubuntu 26.10 and newer releases without a dedicated build, the installer tries the Ubuntu 26.04 package and keeps APT updates enabled. Compatibility depends on the libraries available on your system.

The official DEB also enables the WineGUI repository on supported releases. After installing it, run `sudo apt update`.

</details>

## Features

- **Graphical user-interface** on top of [Wine](https://www.winehq.org/)
- Creating a new machine using an **easy step-by-step wizard**
- **Download & switch Wine versions** with a single click (Vanilla, Staging, Staging-TkG, Wine-Proton, and GE-Proton), selectable per machine
- **Machine icons** default to the Windows version logo. Choose a PNG, SVG, JPEG or ICO file under **Edit Machine → General**. Each clone keeps its own copy. Choose **Reset** and save to restore the Windows logo.
- **Storage location** lets you choose a parent folder for a new machine without changing Preferences. Clones of custom machines stay alongside the original. After reconnecting a drive, choose **View → Refresh**.
- **Application list** per machine (with _search feature_ and _add shortcuts_ to desktop or your menu)
- **Favourites** travel with the machine in `winegui.ini`. Clones inherit favourites and start with their own local launch history.
- Editing, removing and cloning Windows machines _in a breeze_
- Install additional components such as DirectX and DXVK
- Run a program, open the `C:` drive, simulate a reboot or stop all processes

A 64-bit machine can run 32-bit applications through WoW64. If an application needs a native 32-bit Wine prefix, choose a regular Wine runner with 32-bit support. Runners marked **WoW64** and GE-Proton only create 64-bit machines.

<details>
<summary>GE-Proton requirements and compatibility</summary>

WineGUI manages the GE-Proton runtime automatically. Steam is optional. For the standalone binary `.tar.gz`, install Python 3.10 or later.

GE-Proton supports 64-bit machines, including WoW64.

To enable game-specific fixes, set `GAMEID` and `STORE` in the machine’s environment variables to match the [compatibility database](https://umu.openwinecomponents.org/).

</details>

## Contributing

Thank you for considering contributing!

Please, read the dedicated [contributing page](CONTRIBUTING.md).

## Development

[![Pipeline](https://gitlab.melroy.org/melroy/winegui/badges/main/pipeline.svg)](https://gitlab.melroy.org/melroy/winegui/-/pipelines/latest)

### Requirements

WineGUI uses C++23 with [gtkmm 4](https://gtkmm.gnome.org/) and [libadwaita](https://gnome.pages.gitlab.gnome.org/libadwaita/).

The following build dependencies should be met first:

- gcc/g++ (advised: v13 or later) or clang (advised: v18 or later)
- cmake (3.25 or newer)
- git (when building from a Git checkout)
- ninja-build
- libgtkmm-4.0-dev (4.10 or newer)
- libadwaita-1-dev (1.4 or newer)
- nlohmann-json3-dev (3.10 or newer, fetched automatically if unavailable)
- pkg-config

Optionally:

- Ccache (optional, but very much **recommended**)
- python3 (required when `-DPACKAGE=ON` generates Debian metadata)
- rpm (for RPM packaging)
- clangd (v18 or higher, if clangd is used in your IDE)

For formatting and static analysis:

- clang-format (v19)
- cppcheck (v2.18 or higher)

For generating docs:

- doxygen
- graphviz

On Debian, Ubuntu and Linux Mint, run `./scripts/deps.sh` to install build, documentation and packaging dependencies. Install the static analysis and formatting tools and clangd separately if needed.

### Build

From a Git checkout, run `./scripts/build.sh` to build WineGUI with Doxygen documentation. For a release archive, use `WineGUI-Source-*.tar.gz`, which includes the project version in `version.txt`.

To build without documentation, run

```sh
cmake -GNinja -DDOXYGEN=OFF -B build
cmake --build build
```

For a release build, add `-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr` to the first command. List configuration options with `cmake -LAH -N build`.

After editing the source, rebuild with `cmake --build build`.

### Run

Run `ninja -C build run` after building WineGUI.

Alternatively, launch the binary directly.

```sh
./build/bin/winegui
```

### Installation

To install the build, run the following command with write access to the install prefix.

```bash
cmake --install ./build
```

### Debug

Build with debug symbols using `./scripts/build-debug.sh`.

Start GDB from the debug build directory.

```sh
cd build_debug
gdb -ex=run bin/winegui
```

### Tests

WineGUI includes unit tests using the Google Test framework. Tests are located in the `tst/` directory.

Run the C++ tests from the project root with `./scripts/run-tests.sh`. CMake downloads GoogleTest on the first configuration.

To build and run them manually, use

```sh
cmake -GNinja -DUNITTEST=ON -B build_test
cmake --build build_test --target tests
```

To rerun the built tests without rebuilding, use `ctest --test-dir build_test/tst --output-on-failure`.

CI also runs Python tests for Debian packaging, APT repository publication and release links.

```sh
python3 -m unittest discover -s packaging/debian/tests -v
TMPDIR=/dev/shm python3 -m unittest discover -s ops/apt-repository/tests -v
python3 -m unittest discover -s scripts/tests -v
```

### Production

To build DEB and RPM packages together, run

```sh
./scripts/build-prod.sh "DEB;RPM"
```

Pass a semicolon-separated list of CPack generators (`TGZ`, `DEB`, `RPM`). The script recreates `build_prod/`.

To build a DEB manually, run

```sh
cmake -GNinja -DCMAKE_INSTALL_PREFIX:PATH=/usr -DPACKAGE=ON -DCMAKE_BUILD_TYPE=Release -DGSETTINGS_COMPILE:BOOL=FALSE -B build_prod
cmake --build ./build_prod --config Release
cd build_prod
cpack -C Release -G "DEB"
```

Set `-DCHECK_FOR_UPDATE=OFF` to disable startup update checks by default for new configurations.

<details>
<summary>Build an AppImage</summary>

Run `./scripts/build-appimage.sh` to download the build tools and create `build_prod/WineGUI-v<version>-x86_64.AppImage`.

</details>

### Build Doxygen

Generate the API documentation locally in `doc/doxygen/`.

```sh
cmake -GNinja -DDOXYGEN=ON -B build_docs
cmake --build ./build_docs --target Doxygen
```

View the [Doxygen documentation from the latest successful main pipeline](https://gitlab.melroy.org/melroy/winegui/-/jobs/artifacts/main/file/doc/doxygen/index.html?job=build%3Atrixie) while the artifacts are available.

### Memory check

Run `./scripts/build-debug.sh` first. Both Valgrind helpers use `build_debug/bin/winegui`.

- Run `./scripts/valgrind.sh` to check for leaks.
- Run `./scripts/valgrind-plot.sh` to profile heap usage with Massif. Inspect the resulting `build_debug/bin/massif.out.<pid>` with `ms_print`.

### Releasing

Create a release tag in the form `vX.Y.Z` on the intended commit. The release job runs for tag pipelines in the `melroy` namespace. It does not check whether the commit is on `main`.

### CI/CD

CI uses distribution-specific [gtk-cmake-ninja images](https://gitlab.melroy.org/melroy/docker-images/-/blob/main/gtk-cmake-ninja/Dockerfile) from the GitLab registry.
