add_executable(tac_reader_test tac_reader_test.cpp)
target_link_libraries(tac_reader_test PRIVATE INT3402E::ir int3402e_options GTest::gtest_main)
gtest_discover_tests(tac_reader_test PROPERTIES TIMEOUT 10)

add_executable(lowering_test
    control_flow_lowering_test.cpp
    expr_lowering_test.cpp
    integration_lowering_test.cpp
    stmt_lowering_test.cpp)
target_link_libraries(lowering_test PRIVATE
    INT3402E::ir
    INT3402E::sema
    INT3402E::parser
    INT3402E::lexer
    int3402e_options
    GTest::gtest_main)
gtest_discover_tests(lowering_test PROPERTIES TIMEOUT 10)
