add_executable(sema_test
    control_flow_sema_test.cpp
    decl_assign_sema_test.cpp
    expr_sema_test.cpp
    integration_sema_test.cpp
    scope_test.cpp)
target_link_libraries(sema_test PRIVATE
    INT3402E::sema
    INT3402E::parser
    INT3402E::lexer
    int3402e_options
    GTest::gtest_main)
gtest_discover_tests(sema_test PROPERTIES TIMEOUT 10)
