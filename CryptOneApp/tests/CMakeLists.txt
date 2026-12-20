add_executable(cryptone_tests test_main.cpp)
target_link_libraries(cryptone_tests PRIVATE cryptone_core)
add_test(NAME cryptone_tests COMMAND cryptone_tests WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
