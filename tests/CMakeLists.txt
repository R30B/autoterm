add_executable(autoterm_tests
    test_session.cpp
    test_expect.cpp
    test_script.cpp
    test_cli.cpp
    test_lua.cpp
    test_ipc.cpp
    test_session_manager.cpp
    test_cli_session.cpp
)

target_link_libraries(autoterm_tests PRIVATE
    autoterm_lib
    GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(autoterm_tests
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)
