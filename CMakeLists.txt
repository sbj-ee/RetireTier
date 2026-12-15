cmake_minimum_required(VERSION 3.21)

project(Tierline
  VERSION 0.1.0
  DESCRIPTION "Local, private retirement scenario planner"
  LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(TIERLINE_BUILD_TESTS "Build unit and golden tests" ON)
option(TIERLINE_BUILD_CLI "Build the tierline-cli tool" ON)
option(TIERLINE_BUILD_QT "Build the Qt 6 desktop shell (stub; not part of 0.1.0)" OFF)
option(TIERLINE_WERROR "Treat compiler warnings as errors" OFF)

include(cmake/Dependencies.cmake)
include(cmake/Warnings.cmake)

configure_file(core/include/tierline/version.hpp.in
  ${CMAKE_CURRENT_BINARY_DIR}/generated/tierline/version.hpp @ONLY)

add_subdirectory(core)

if(TIERLINE_BUILD_CLI)
  add_subdirectory(cli)
endif()

if(TIERLINE_BUILD_QT)
  add_subdirectory(app)
endif()

if(TIERLINE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
