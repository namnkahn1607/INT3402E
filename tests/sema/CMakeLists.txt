add_executable(sema_test
    scope_test.cpp)
target_link_libraries(sema_test PRIVATE
    INT3402E::sema
    int3402e_options
    GTest::gtest_main)
gtest_discover_tests(sema_test PROPERTIES TIMEOUT 10)
