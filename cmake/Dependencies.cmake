# Third-party dependencies are fetched from pinned release archives and
# verified by SHA-256 before use. No network access happens at run time.
include(FetchContent)

if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

FetchContent_Declare(nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(nlohmann_json)

if(RETIRETIER_BUILD_TESTS)
  FetchContent_Declare(Catch2
    URL https://github.com/catchorg/Catch2/archive/refs/tags/v3.7.1.tar.gz
    URL_HASH SHA256=c991b247a1a0d7bb9c39aa35faf0fe9e19764213f28ffba3109388e62ee0269c)
  FetchContent_MakeAvailable(Catch2)
endif()

# libsodium for encrypted plan files (Argon2id + XChaCha20-Poly1305).
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(LIBSODIUM QUIET IMPORTED_TARGET libsodium)
endif()
if(NOT TARGET PkgConfig::LIBSODIUM)
  find_path(LIBSODIUM_INCLUDE_DIR
    NAMES sodium.h
    HINTS /opt/homebrew/include /usr/local/include)
  find_library(LIBSODIUM_LIBRARY
    NAMES sodium libsodium
    HINTS /opt/homebrew/lib /usr/local/lib)
  if(NOT LIBSODIUM_INCLUDE_DIR OR NOT LIBSODIUM_LIBRARY)
    message(FATAL_ERROR
      "libsodium is required to build RetireTier (Argon2id + XChaCha20-Poly1305 encrypted plans).\n"
      "Install it with:\n"
      "  Ubuntu/Debian: sudo apt-get install libsodium-dev\n"
      "  macOS:         brew install libsodium")
  endif()
  add_library(retiretier-libsodium UNKNOWN IMPORTED)
  set_target_properties(retiretier-libsodium PROPERTIES
    IMPORTED_LOCATION "${LIBSODIUM_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${LIBSODIUM_INCLUDE_DIR}")
  set(RETIRETIER_LIBSODIUM_TARGET retiretier-libsodium)
else()
  set(RETIRETIER_LIBSODIUM_TARGET PkgConfig::LIBSODIUM)
endif()
