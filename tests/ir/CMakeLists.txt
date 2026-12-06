add_executable(tac_reader_test tac_reader_test.cpp)
target_link_libraries(tac_reader_test PRIVATE INT3402E::ir int3402e_options GTest::gtest_main)
gtest_discover_tests(tac_reader_test PROPERTIES TIMEOUT 10)

add_executable(tac_interpreter_test tac_interpreter_test.cpp)
target_link_libraries(tac_interpreter_test PRIVATE
    INT3402E::ir
    INT3402E::sema
    INT3402E::parser
    INT3402E::lexer
    int3402e_options
    GTest::gtest_main)
target_compile_definitions(tac_interpreter_test PRIVATE
    INT3402E_CORPUS_DIR="${PROJECT_SOURCE_DIR}/tests/corpus"
    INT3402E_TAC_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/codegen/tac")
gtest_discover_tests(tac_interpreter_test PROPERTIES TIMEOUT 10)

add_executable(tac_printer_test tac_printer_test.cpp)
target_link_libraries(tac_printer_test PRIVATE
    INT3402E::ir
    INT3402E::sema
    INT3402E::parser
    INT3402E::lexer
    int3402e_options
    GTest::gtest_main)
target_compile_definitions(tac_printer_test PRIVATE
    INT3402E_CORPUS_DIR="${PROJECT_SOURCE_DIR}/tests/corpus")
gtest_discover_tests(tac_printer_test PROPERTIES TIMEOUT 10)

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

find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME DumpIrCli
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/dump_ir_cli_test.py"
            "$<TARGET_FILE:int3402e>")
    set_tests_properties(DumpIrCli PROPERTIES TIMEOUT 15)
endif()
