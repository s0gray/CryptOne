add_executable(cryptone main.cpp Console.cpp)
target_link_libraries(cryptone PRIVATE cryptone_vault)
if(WIN32)
    target_link_libraries(cryptone PRIVATE shell32)
endif()
install(TARGETS cryptone RUNTIME DESTINATION bin)

if(CRYPTONE_BUILD_TESTS)
    # end-to-end run of the CLI: two "machines" share one backend folder
    add_test(NAME cryptone_cli_smoke
        COMMAND ${CMAKE_COMMAND} -DCRYPTONE=$<TARGET_FILE:cryptone> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/smoke
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_smoke.cmake)
endif()
