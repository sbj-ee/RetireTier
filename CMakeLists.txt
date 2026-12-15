cmake_minimum_required(VERSION 3.21)

project(RetireTier
  VERSION 0.1.1
  DESCRIPTION "Local, private retirement scenario planner"
  LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(RETIRETIER_BUILD_TESTS "Build unit and golden tests" ON)
option(RETIRETIER_BUILD_CLI "Build the retiretier-cli tool" ON)
option(RETIRETIER_BUILD_QT "Build the Qt 6 desktop app (needs Qt 6.2 or later)" OFF)
option(RETIRETIER_WERROR "Treat compiler warnings as errors" OFF)

include(cmake/Dependencies.cmake)
include(cmake/Warnings.cmake)

configure_file(core/include/retiretier/version.hpp.in
  ${CMAKE_CURRENT_BINARY_DIR}/generated/retiretier/version.hpp @ONLY)

if(RETIRETIER_BUILD_TESTS)
  enable_testing()
endif()

add_subdirectory(core)

if(RETIRETIER_BUILD_CLI)
  add_subdirectory(cli)
endif()

if(RETIRETIER_BUILD_QT)
  add_subdirectory(app)
endif()

if(RETIRETIER_BUILD_TESTS)
  add_subdirectory(tests)
endif()
