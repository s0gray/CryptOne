add_library(cryptone_core STATIC
    ConfigFile.cpp
    CryptoGate.cpp
    CryptOne.cpp
    FileTools.cpp
    IniFileTools.cpp
    KeyFile.cpp
    Process.cpp
    SodiumGate.cpp
    Tools.cpp
)
target_include_directories(cryptone_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(cryptone_core PUBLIC ${SODIUM_TARGET})

if(WIN32)
    target_compile_definitions(cryptone_core PUBLIC WIN32 UNICODE _UNICODE _CONSOLE _CRT_SECURE_NO_WARNINGS NOMINMAX)
    target_link_libraries(cryptone_core PUBLIC shell32)
endif()

add_executable(CryptOne CryptOneApp.cpp)
target_link_libraries(CryptOne PRIVATE cryptone_core)

if(CRYPTONE_INSTALL_LEGACY)
    install(TARGETS CryptOne RUNTIME DESTINATION bin)
endif()
