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
  <img src="misc/winegui_screenshots.gif" alt="WineGUI in action">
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

The official DEB also enables the WineGUI repository on supported releases. After installing it, run `sudo apt update`.

</details>

## Features

- **Graphical user-interface** on top of [Wine](https://www.winehq.org/)
- Creating a new machine using an **easy step-by-step wizard**
- **Download & switch Wine versions** with a single click (Vanilla, Staging, Staging-TkG, Wine-Proton, and GE-Proton), selectable per machine
- **Application list** per machine (with _search feature_ and _add shortcuts_ to desktop or your menu)
- **Favourites** travel with the machine in `winegui.ini`. Clones inherit favourites and start with their own local launch history.
- Editing, removing and cloning Windows machines _in a breeze_
- Configure window **installing additional software** with just a single click (like installing DirectX, DXVK, ..)
- **One-button click** to run a program, open the `C:` drive, simulate a reboot or kill all processes

<details>
<summary>GE-Proton requirements and compatibility</summary>

WineGUI manages the GE-Proton runtime automatically. Steam is optional. For the standalone binary `.tar.gz`, install Python 3.10 or later.

GE-Proton supports win64 and WoW64 bottles. For a 32-bit bottle, choose a regular Wine runner.

To enable game-specific fixes, set `GAMEID` and `STORE` in the machine’s environment variables to match the [compatibility database](https://umu.openwinecomponents.org/).

</details>

## Contributing

Thank you for considering contributing!

Please, read the dedicated [contributing page](CONTRIBUTING.md).

## Development

[![Pipeline](https://gitlab.melroy.org/melroy/winegui/badges/main/pipeline.svg)](https://gitlab.melroy.org/melroy/winegui/-/pipelines/latest)

More information about Gtkmm4 can be found on the official [GTK documentation site](https://gtkmm.gnome.org/en/documentation.html).

### Requirements

WineGUI uses C++ with [gtkmm 4](https://gtkmm.gnome.org/) and [libadwaita](https://gnome.pages.gitlab.gnome.org/libadwaita/).

The following build dependencies should be met first:

- gcc/g++ (advised: v13 or later) or clang (advised: v18 or later)
- cmake (3.25 or newer)
- git (when building from a Git checkout)
- ninja-build
- libgtkmm-4.0-dev (4.10 or newer)
- libadwaita-1-dev (1.4 or newer)
- nlohmann-json3-dev
- pkg-config

Optionally:

- Ccache (optional, but very much **recommended**)
- python3 (for Debian packaging)
- rpm (for RPM packaging)
- clangd (v18 or higher, if clangd is used in your IDE)

**Dependencies for testing:**

- clang-format (v19)
- cppcheck (v2.18 or higher)

For generating docs:

- doxygen
- graphviz

On Debian, Ubuntu and Linux Mint, run `./scripts/deps.sh` to install build, documentation and packaging dependencies. Install the testing tools and clangd separately if needed.

### Build

Run script: `./scripts/build.sh`

_Or_ execute:

```bash
# Prepare
cmake -GNinja -B build
# Build WineGUI
cmake --build ./build
```

Optionally, use the VSCode `CMake Tools` extension to start the build or build with debug targets.

#### Building from source

Building from the source code archive files (eg. `tar.gz`) is just as easy, however be sure to download the **specially prepared** `WineGUI-Source-*.tar.gz` archive file (instead of the GitLab generated source archives).  
This WineGUI source archive contains the `version.txt` meaning the tarball is aware of the project version during the build.

There are various CMake options/variables flags you can set. Use `cmake -LAH` to see all options. For example (release build with `/usr` install prefix):

```bash
cmake -GNinja -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX:PATH=/usr
```

Then execute the build using: `cmake --build ./build` as shown earlier.

### Run

Execute: `ninja -C build run`

Or execute the binary directly:

```sh
./build/bin/winegui
```

### Rebuild

Configuring the Ninja build system via CMake is often only needed once (`cmake -GNinja -B build`), after that just execute:

```bash
cmake --build ./build
```

Or just: `ninja` within the build directory.  
Clean the build via: `ninja clean`.

_Hint:_ Run `ninja help` for all available targets.

### Installation

If you would like to install the build targets (when build from source) on your machine, you can execute:

```bash
cmake --install ./build
```

### Debug

You can use the helper script: `./scripts/build-debug.sh`

Start debugging in [GDB (GNU Debugger)](https://cs.brown.edu/courses/cs033/docs/guides/gdb.pdf):

```sh
cd build_debug
gdb -ex=run bin/winegui
```

### Tests

WineGUI includes unit tests using the Google Test framework. Tests are located in the `tst/` directory.

#### Quick Start

Run all unit tests using the helper script:

```sh
./scripts/run-tests.sh
```

#### Manual Testing

To build and run tests manually:

```bash
# Build with unit tests enabled
cmake -GNinja -DDOXYGEN:BOOL=FALSE -DUNITTEST:BOOL=TRUE -B build_test
cmake --build ./build_test

# Run all tests
ninja -C build_test tests

# Or use CTest directly
cd build_test
ctest --verbose --output-on-failure
```

### Production

For production build DEB + RPM packages, you can run the script:

```sh
./scripts/build-prod.sh "DEB;RPM"
```

First parameter is required and should be a semicolon separated list of packages to build. Some valid options are: `TGZ`, `DEB`, `RPM`. See `cpack --help` for more information.

Or build manually:

```sh
cmake -GNinja -DCMAKE_INSTALL_PREFIX:PATH=/usr -DPACKAGE -DCMAKE_BUILD_TYPE=Release -DGSETTINGS_COMPILE:BOOL=FALSE -B build_prod
cmake --build ./build_prod --config Release
cd build_prod
cpack -C Release -G "DEB"
```

_Hint:_ You can disable the automatic startup version check by setting the `-DCHECK_FOR_UPDATE=OFF` variable. This will write the config init file with `CheckForUpdatesStartup` set to `false` (instead of `true`). Which is used for _rolling release_ Linux distros.

<details>
<summary>Build an AppImage</summary>

Run `./scripts/build-appimage.sh` to download the build tools and create `build_prod/WineGUI-v<version>-x86_64.AppImage`.

</details>

### Build Doxygen

Or build with generated doxygen files locally:

```sh
cmake -GNinja -DDOXYGEN=ON -B build_docs
cmake --build ./build_docs --target Doxygen
```

### Documentation

See latest [WineGUI Doxygen webpage](https://gitlab.melroy.org/melroy/winegui/-/jobs/artifacts/main/file/doc/doxygen/index.html?job=test-build).

### Memory check

First build the (Linux) target including _debug symbols_ (see [Debug](#debug) section above). Binary should be present in the `build/bin` directory.

Next, check for memory leaks using `valgrind` by executing:

```sh
./scripts/valgrind.sh
```

Or to generate a memory usage plot in [massif format](https://valgrind.org/docs/manual/ms-manual.html), execute:

```sh
./scripts/valgrind-plot.sh
```

### Releasing

Before you can make a new release, align the version number in WineGUI with the version you want to release.
Then create a new tagged version in Gitlab with the same version name.

_Note:_ Only a `release tag` on the `main` branch will trigger the publish task.

### CI/CD

For continuous integration & delivery we use [our Dockerfile](https://gitlab.melroy.org/melroy/docker-images/-/blob/main/gtk-cmake-ninja/Dockerfile). Also hosted, build and deployed on this GitLab server.

However, the same image (`gtk-cmake-ninja`) is also shared on [Dockerhub](https://hub.docker.com/r/danger89/gtk-cmake-ninja).
