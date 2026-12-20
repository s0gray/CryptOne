add_library(cryptone_vault STATIC
    src/Catalog.cpp
    src/Crypto.cpp
    src/KeySlots.cpp
    src/LocalFolderBackend.cpp
    src/Vault.cpp
)
target_include_directories(cryptone_vault PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(cryptone_vault PUBLIC ${SODIUM_TARGET} ${SQLITE_TARGET})
target_compile_features(cryptone_vault PUBLIC cxx_std_17)
if(MSVC)
    target_compile_options(cryptone_vault PUBLIC /W4 /utf-8)
else()
    target_compile_options(cryptone_vault PUBLIC -Wall -Wextra)
endif()
if(WIN32)
    target_compile_definitions(cryptone_vault PUBLIC NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()
# std::filesystem needs libstdc++fs with GCC 8
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9)
    target_link_libraries(cryptone_vault PUBLIC stdc++fs)
endif()

if(CRYPTONE_BUILD_TESTS)
    add_executable(cryptone_vault_tests tests/vault_tests.cpp)
    target_link_libraries(cryptone_vault_tests PRIVATE cryptone_vault)
    add_test(NAME cryptone_vault_tests COMMAND cryptone_vault_tests)
endif()
