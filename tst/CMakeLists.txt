include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/52eb8108c5bdec04579160ae17225d66034bd723.zip
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()

add_executable(bottle_config_migration_test
  bottle_config_migration_test.cc
)
target_compile_features(bottle_config_migration_test PUBLIC cxx_std_23)
set_target_properties(bottle_config_migration_test PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(bottle_config_migration_test PRIVATE
  ${CMAKE_SOURCE_DIR}/include
  ${CMAKE_BINARY_DIR}
)
target_link_libraries(bottle_config_migration_test PRIVATE
  ${PROJECT_TEST_TARGET_LIB}-bottle-config
  gtest_main
)
add_test(NAME bottle_config_migration_test COMMAND bottle_config_migration_test)

pkg_check_modules(GIO_UNIX REQUIRED IMPORTED_TARGET gio-unix-2.0)

add_executable(helper_test
  helper_test.cc
)
target_compile_features(helper_test PUBLIC cxx_std_23)
set_target_properties(helper_test PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(helper_test PRIVATE
  ${CMAKE_SOURCE_DIR}/include
  ${CMAKE_BINARY_DIR}
)
target_link_libraries(helper_test PRIVATE
  PkgConfig::GIO_UNIX
  ${PROJECT_TEST_TARGET_LIB}-bottle-config
  gtest_main
)
add_test(NAME helper_test COMMAND helper_test)
set_tests_properties(helper_test PROPERTIES ENVIRONMENT "XDG_DATA_HOME=${CMAKE_BINARY_DIR}/test-xdg")

add_executable(wine_runner_test
  wine_runner_test.cc
)
target_compile_features(wine_runner_test PUBLIC cxx_std_23)
set_target_properties(wine_runner_test PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(wine_runner_test PRIVATE
  ${CMAKE_SOURCE_DIR}/include
  ${CMAKE_BINARY_DIR}
)
target_link_libraries(wine_runner_test PRIVATE
  ${PROJECT_TEST_TARGET_LIB}-bottle-config
  gtest_main
)
add_test(NAME wine_runner_test COMMAND wine_runner_test)

add_executable(umu_launcher_manager_test
  umu_launcher_manager_test.cc
)
target_compile_features(umu_launcher_manager_test PUBLIC cxx_std_23)
set_target_properties(umu_launcher_manager_test PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(umu_launcher_manager_test PRIVATE
  ${CMAKE_SOURCE_DIR}/include
  ${CMAKE_BINARY_DIR}
)
target_link_libraries(umu_launcher_manager_test PRIVATE
  ${PROJECT_TEST_TARGET_LIB}-bottle-config
  gtest_main
)
add_test(NAME umu_launcher_manager_test COMMAND umu_launcher_manager_test)

add_executable(overflow_toolbar_test overflow_toolbar_test.cc ${CMAKE_SOURCE_DIR}/src/overflow_toolbar.cc)
target_include_directories(overflow_toolbar_test PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(overflow_toolbar_test PRIVATE PkgConfig::GTKMM)
add_test(NAME overflow_toolbar_test COMMAND overflow_toolbar_test)
set_tests_properties(overflow_toolbar_test PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "G_DEBUG=fatal-criticals")

add_custom_target(tests
  COMMAND env GTEST_COLOR=1 ${CMAKE_CTEST_COMMAND} --verbose --output-on-failure
  DEPENDS bottle_config_migration_test helper_test wine_runner_test umu_launcher_manager_test overflow_toolbar_test
  WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/tst
  COMMENT "Execute all unit tests"
  VERBATIM
)
