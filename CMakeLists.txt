cmake_minimum_required(VERSION 3.16)
project(CryptOne VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CRYPTONE_BUILD_TESTS "Build tests" ON)

# libsodium: vcpkg on Windows (unofficial-sodium), pkg-config on Linux and macOS
find_package(unofficial-sodium CONFIG QUIET)
if(unofficial-sodium_FOUND)
    set(SODIUM_TARGET unofficial-sodium::sodium)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)
    set(SODIUM_TARGET PkgConfig::SODIUM)
endif()

add_subdirectory(CryptOneApp)

if(CRYPTONE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(CryptOneApp/tests)
endif()
