cmake_minimum_required(VERSION 3.21)

project(RetireTier
  VERSION 0.26.0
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
# Documentation in share/doc/retiretier (GNUInstallDirs would use the project name's case).
if(NOT CMAKE_INSTALL_DOCDIR)
  set(CMAKE_INSTALL_DOCDIR "share/doc/retiretier" CACHE PATH "Documentation (README, docs, examples)" FORCE)
endif()
include(GNUInstallDirs)

# Installed data: the rules and the market history, where the programs look
# for them (next to bin/, in ../share/retiretier).
set(RETIRETIER_INSTALL_DATADIR "${CMAKE_INSTALL_DATADIR}/retiretier")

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

install(DIRECTORY rules/ DESTINATION "${RETIRETIER_INSTALL_DATADIR}/rules")
install(FILES data/returns/us-annual.json data/returns/README.md
  DESTINATION "${RETIRETIER_INSTALL_DATADIR}/data/returns")
install(FILES README.md CHANGELOG.md LICENSE DESTINATION "${CMAKE_INSTALL_DOCDIR}")
install(DIRECTORY docs/ DESTINATION "${CMAKE_INSTALL_DOCDIR}/docs")

# ---------------------------------------------------------------------------
# Packaging (CPack: Debian/Ubuntu .deb)
# ---------------------------------------------------------------------------
set(CPACK_PACKAGE_NAME "retiretier")
set(CPACK_PACKAGE_VENDOR "RetireTier")
set(CPACK_PACKAGE_CONTACT "RetireTier Maintainers <https://github.com/sbj-ee/RetireTier>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Local, private retirement scenario planner")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/sbj-ee/RetireTier")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
  set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
else()
  set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "amd64")
endif()
set(CPACK_DEBIAN_FILE_NAME "retiretier-${PROJECT_VERSION}-Linux-${CPACK_DEBIAN_PACKAGE_ARCHITECTURE}.deb")
include(CPack)
