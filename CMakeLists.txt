cmake_minimum_required(VERSION 3.25)

set(PROJECT_NAME WineGUI)
set(PROJECT_TARGET winegui)
set(PROJECT_TEST_TARGET_LIB winegui-test-lib)
set(PROJECT_SPDX_LICENSE "AGPL-3.0-only")

option(DOXYGEN "Build Documentation" OFF)
option(PACKAGE "Build packages in release mode" OFF)
option(APPIMAGE "Download AppImage build tooling (used by scripts/build-appimage.sh)" OFF)
option(CHECK_FOR_UPDATE "Check for updates during startup" ON)
option(UNITTEST "Build unit tests" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

# If we have a git folder, get GIT_TAG_VERSION from most recent git tag
if(EXISTS "${CMAKE_SOURCE_DIR}/.git")
  include(git_version)
  set(LOCAL_PROJECT_VERSION ${GIT_TAG_VERSION})
else()
  # In source archives there is no .git folder present.
  # If CUSTOM_PROJECT_VERSION is defined use it as version.
  if(DEFINED CUSTOM_PROJECT_VERSION)
      set(LOCAL_PROJECT_VERSION "${CUSTOM_PROJECT_VERSION}")
  elseif(EXISTS "${CMAKE_SOURCE_DIR}/version.txt")
    # Read version from version.txt file
    file(READ "version.txt" LOCAL_PROJECT_VERSION)
  else()
    # Fallback to version 1.0.0
    set(LOCAL_PROJECT_VERSION "1.0.0")
  endif()
endif()

# Include cmake GTK GSettings schema
include(g_settings)

project(${PROJECT_NAME}
  VERSION ${LOCAL_PROJECT_VERSION}
  DESCRIPTION "WineGUI is a user-friendly WINE graphical interface"
  LANGUAGES CXX)

message(STATUS "Project version: ${PROJECT_VERSION}")
message(STATUS "Build type: ${CMAKE_BUILD_TYPE}")
message(STATUS "Create packages: ${PACKAGE}")
message(STATUS "Generate documentation: ${DOXYGEN}")

# Download AppImage build tooling (linuxdeploy, GTK plugin, appimagetool).
# Requires PROJECT_VERSION, so include after project().
if(APPIMAGE)
  include(appimage)
endif()

# Global CMake settings
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -Werror")
set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -g")
set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -O3 -DNDEBUG")

find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
  set(CMAKE_C_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
  set(CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
endif()

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

# Use the package PkgConfig to detect GTK+ headers/library files (gtkmm 4.10+ for Gtk::FileDialog)
find_package(PkgConfig REQUIRED)
PKG_CHECK_MODULES(GTKMM REQUIRED IMPORTED_TARGET gtkmm-4.0>=4.10)

# JSON parser (header-only, used for the GitHub API responses of the Wine runner downloads)
# Debian/Ubuntu package: nlohmann-json3-dev. Fallback: fetch a checksum-pinned copy at configure time.
find_package(nlohmann_json 3.10 QUIET)
if(NOT nlohmann_json_FOUND)
  message(STATUS "nlohmann_json not found on the system, fetching it via FetchContent instead")
  include(FetchContent)
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
  )
  FetchContent_MakeAvailable(nlohmann_json)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

set (DATADIR share CACHE PATH "datadir")

# Production build and packaging is ON
if("${CMAKE_BUILD_TYPE}" STREQUAL "Release" AND PACKAGE)
  # Include CPack packaging settings
  include(packaging)
endif()

configure_file(include/project_config.h.in ${CMAKE_BINARY_DIR}/project_config.h)

set(HEADERS
  include/app_list_model_column.h
  include/app_list_struct.h
  include/application.h
  include/main_window.h
  include/overflow_toolbar.h
  include/responsive_box.h
  include/add_app_window.h
  include/remove_app_window.h
  include/create_shortcut_window.h
  include/preferences_window.h
  include/bottle_edit_window.h
  include/bottle_clone_window.h
  include/bottle_configure_env_var_window.h
  include/bottle_configure_window.h
  include/busy_dialog.h
  include/dialog_window.h
  include/bottle_manager.h
  include/bottle_config_file.h
  include/custom_machines.h
  include/bottle_item.h
  include/machine_icon.h
  include/machine_status.h
  include/bottle_new_assistant.h
  include/about_dialog.h
  include/general_config_file.h
  include/helper.h
  include/signal_controller.h
  include/wine_runner_types.h
  include/wine_runner_manager.h
  include/wine_runner_install_task.h
  include/wine_runner_window.h
  include/runner_removal_dialog.h
  include/umu_launcher_manager.h
)

set(SOURCES
  src/application.cc
  src/main.cc
  src/main_window.cc
  src/dashboard.cc
  src/launch_history.cc
  src/application_panel.cc
  src/overflow_toolbar.cc
  src/add_app_window.cc
  src/remove_app_window.cc
  src/create_shortcut_window.cc
  src/preferences_window.cc
  src/bottle_edit_window.cc
  src/bottle_clone_window.cc
  src/bottle_configure_env_var_window.cc
  src/bottle_configure_window.cc
  src/busy_dialog.cc
  src/dialog_window.cc
  src/bottle_manager.cc
  src/bottle_config_file.cc
  src/bottle_item.cc
  src/bottle_new_assistant.cc
  src/about_dialog.cc
  src/general_config_file.cc
  src/helper.cc
  src/wine_executables.cc
  src/signal_controller.cc
  src/wine_runner_manager.cc
  src/wine_runner_install_task.cc
  src/wine_runner_window.cc
  src/umu_launcher_manager.cc
  ${HEADERS}
)

if(NOT UNITTEST)
  pkg_check_modules(ADWAITA REQUIRED IMPORTED_TARGET libadwaita-1>=1.4)

  # Install and recompile glib gsettings schema
  add_schema("org.melroy.winegui.gschema.xml" GSCHEMA_RING)

  add_executable(${PROJECT_TARGET} ${GSCHEMA_RING} ${SOURCES})

  # Set C++ standard to C++23 and disable C++ extensions
  set_target_properties(${PROJECT_TARGET} PROPERTIES CXX_STANDARD 23)
  set_target_properties(${PROJECT_TARGET} PROPERTIES CXX_EXTENSIONS OFF)

  # Linking Threads, GTKMM and nlohmann JSON
  target_link_libraries(${PROJECT_TARGET} Threads::Threads ${CMAKE_THREAD_LIBS_INIT} ${GTKMM_LIBRARIES} PkgConfig::ADWAITA nlohmann_json::nlohmann_json)

  target_include_directories(${PROJECT_TARGET} PRIVATE ${GTKMM_INCLUDE_DIRS} ${PROJECT_SOURCE_DIR}/include ${CMAKE_BINARY_DIR})
  target_link_directories(${PROJECT_TARGET} PRIVATE ${GTKMM_LIBRARY_DIRS})
  target_compile_options(${PROJECT_TARGET} PRIVATE ${GTKMM_CFLAGS_OTHER})

  install(TARGETS ${PROJECT_TARGET} RUNTIME DESTINATION "bin" COMPONENT applications)
  install(FILES misc/winegui.desktop DESTINATION ${DATADIR}/applications)
  install(FILES misc/winegui.png DESTINATION ${DATADIR}/icons/hicolor/48x48/apps)
  install(FILES misc/winegui.svg DESTINATION ${DATADIR}/icons/hicolor/scalable/apps)
  install(DIRECTORY images DESTINATION ${DATADIR}/winegui)
  # Windows test applications (eg. the DXVK GPU test), shipped as-is
  install(DIRECTORY apps DESTINATION ${DATADIR}/winegui)
  # Could be easily extended with eg. scripts:
  #   DIRECTORY images scripts/ DESTINATION ....
  #   PATTERN "scripts/*"

  # To create 'make run'
  add_custom_target( run
    COMMAND "bin/${PROJECT_TARGET}" 
    COMMENT "Starting up..." )

## Below for Unit testing only ##
else()
  # Build separate libraries for unit testing
  add_library(${PROJECT_TEST_TARGET_LIB}-bottle-config STATIC
    src/bottle_config_file.cc
    src/helper.cc
    src/wine_executables.cc
    src/wine_runner_manager.cc
    src/umu_launcher_manager.cc
  )

  # Set C++23 for all libs
  target_compile_features(${PROJECT_TEST_TARGET_LIB}-bottle-config PUBLIC cxx_std_23)
  set_target_properties(${PROJECT_TEST_TARGET_LIB}-bottle-config PROPERTIES CXX_EXTENSIONS OFF)

  # Link required external libraries
  target_include_directories(${PROJECT_TEST_TARGET_LIB}-bottle-config PUBLIC
    ${PROJECT_SOURCE_DIR}/include
    ${CMAKE_BINARY_DIR}
    ${GTKMM_INCLUDE_DIRS}
  )
  target_link_libraries(${PROJECT_TEST_TARGET_LIB}-bottle-config PUBLIC
    ${GTKMM_LIBRARIES}
    nlohmann_json::nlohmann_json
  )
  target_link_directories(${PROJECT_TEST_TARGET_LIB}-bottle-config PUBLIC
    ${GTKMM_LIBRARY_DIRS}
  )
  target_compile_options(${PROJECT_TEST_TARGET_LIB}-bottle-config PUBLIC
    ${GTKMM_CFLAGS_OTHER}
  )

  # Add test subdirectory
  add_subdirectory(tst)
endif()

############
# Doxygen  #
############
if(DOXYGEN)
  include(doxygen)
endif()
