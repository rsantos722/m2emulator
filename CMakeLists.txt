cmake_minimum_required(VERSION 3.24)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" M2EMU_VERSION LIMIT_COUNT 1)

project(m2emulator
  VERSION "${M2EMU_VERSION}"
  DESCRIPTION "Cross-platform emulator for 3DO M2 / M2X software"
  LANGUAGES C CXX
)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type (Debug, Release, RelWithDebInfo)" FORCE)
endif()

if(APPLE AND NOT IOS)
  list(PREPEND CMAKE_PREFIX_PATH "/opt/homebrew" "/usr/local")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerWarnings)

add_library(m2_project_options INTERFACE)
m2_apply_project_options(m2_project_options)
target_compile_definitions(m2_project_options INTERFACE
  M2EMU_VERSION="${PROJECT_VERSION}"
)

option(M2_BUILD_CLI "Build the headless CLI runner" ON)
option(M2_BUILD_GUI "Build the Qt 6 desktop frontend when dependencies are available" ON)
option(M2_REQUIRE_GUI "Fail configure if M2_BUILD_GUI=ON and GUI dependencies are missing" OFF)
option(M2_BUILD_TESTS "Build the unit tests" ON)

include(LibChdr)
add_subdirectory(src/core)
add_subdirectory(src/frontend)

if(M2_BUILD_CLI)
  add_subdirectory(src/cli)
endif()

if(M2_BUILD_GUI)
  find_package(Qt6 6.5 CONFIG QUIET COMPONENTS Widgets OpenGLWidgets)
  find_package(SDL3 3.2 CONFIG QUIET)
  if(TARGET Qt6::Widgets AND TARGET Qt6::OpenGLWidgets AND TARGET SDL3::SDL3)
    add_subdirectory(src/qt)
  elseif(M2_REQUIRE_GUI)
    message(FATAL_ERROR "m2emu requires Qt >= 6.5 (Widgets, OpenGLWidgets) and SDL >= 3.2 (audio, gamepads)")
  else()
    message(STATUS "Qt 6 Widgets/OpenGLWidgets or SDL3 missing: skipping m2emu desktop frontend")
  endif()
endif()

if(M2_BUILD_TESTS)
  include(CTest)
  enable_testing()
  add_subdirectory(tests)
endif()
