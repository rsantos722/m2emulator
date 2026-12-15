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
set(M2EMU_REPOSITORY "rsantos722/m2emulator" CACHE STRING "GitHub owner/repo used for project links and update checks")
target_compile_definitions(m2_project_options INTERFACE
  M2EMU_VERSION="${PROJECT_VERSION}"
  M2EMU_REPOSITORY="${M2EMU_REPOSITORY}"
)

option(M2_BUILD_CLI "Build the headless CLI runner" ON)
option(M2_BUILD_GUI "Build the Qt 6 desktop frontend when dependencies are available" ON)
option(M2_REQUIRE_GUI "Fail configure if M2_BUILD_GUI=ON and GUI dependencies are missing" OFF)
option(M2_BUILD_TESTS "Build the unit tests" ON)
option(M2_ENABLE_LTO "Enable link-time optimization for Release builds when supported by the toolchain" ON)

include(LibChdr)
add_subdirectory(src/core)
add_subdirectory(src/frontend)

if(M2_BUILD_CLI)
  add_subdirectory(src/cli)
endif()

if(M2_BUILD_GUI)
  find_package(Qt6 6.5 CONFIG QUIET COMPONENTS Widgets OpenGLWidgets Network)
  find_package(SDL3 3.2 CONFIG QUIET)
  if(TARGET Qt6::Widgets AND TARGET Qt6::OpenGLWidgets AND TARGET Qt6::Network AND TARGET SDL3::SDL3)
    add_subdirectory(src/qt)
  elseif(M2_REQUIRE_GUI)
    message(FATAL_ERROR "m2emulator requires Qt >= 6.5 (Widgets, OpenGLWidgets, Network) and SDL >= 3.2 (audio, gamepads)")
  else()
    message(STATUS "Qt 6 Widgets/OpenGLWidgets/Network or SDL3 missing: skipping m2emulator desktop frontend")
  endif()
endif()

if(M2_BUILD_TESTS)
  include(CTest)
  enable_testing()
  add_subdirectory(tests)
endif()

if(M2_ENABLE_LTO)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT M2_IPO_SUPPORTED LANGUAGES CXX)
  if(M2_IPO_SUPPORTED)
    set(M2_LTO_TARGETS m2core m2frontend)
    foreach(candidate m2emulator-cli m2emulator)
      if(TARGET ${candidate})
        list(APPEND M2_LTO_TARGETS ${candidate})
      endif()
    endforeach()
    if(M2_BUILD_TESTS)
      get_property(test_targets DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests" PROPERTY BUILDSYSTEM_TARGETS)
      list(APPEND M2_LTO_TARGETS ${test_targets})
    endif()
    foreach(target IN LISTS M2_LTO_TARGETS)
      set_target_properties(${target} PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    endforeach()
  else()
    message(STATUS "M2_ENABLE_LTO: toolchain lacks IPO/LTO support; continuing without LTO")
  endif()
endif()
