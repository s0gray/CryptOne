cmake_minimum_required(VERSION 3.16)
project(CryptOne VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CRYPTONE_BUILD_TESTS "Build tests" ON)
# CryptOne and cryptone would collide in one bin folder on Windows and macOS
option(CRYPTONE_INSTALL_LEGACY "Install the legacy CryptOne 1.x tool" OFF)

# libsodium: vcpkg on Windows (unofficial-sodium), pkg-config on Linux and macOS
find_package(unofficial-sodium CONFIG QUIET)
if(unofficial-sodium_FOUND)
    set(SODIUM_TARGET unofficial-sodium::sodium)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)
    set(SODIUM_TARGET PkgConfig::SODIUM)
endif()

# SQLite: vcpkg on Windows (unofficial-sqlite3), CMake's FindSQLite3 elsewhere
find_package(unofficial-sqlite3 CONFIG QUIET)
if(unofficial-sqlite3_FOUND)
    set(SQLITE_TARGET unofficial::sqlite3::sqlite3)
else()
    find_package(SQLite3 REQUIRED)
    set(SQLITE_TARGET SQLite::SQLite3)
endif()

if(CRYPTONE_BUILD_TESTS)
    enable_testing()
endif()

# vault core (phase 1) and its command line tool `cryptone`
add_subdirectory(core)
add_subdirectory(cli)

# legacy 1.x tool `CryptOne` (folder -> encrypted archive)
add_subdirectory(CryptOneApp)

if(CRYPTONE_BUILD_TESTS)
    add_subdirectory(CryptOneApp/tests)
endif()
