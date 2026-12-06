add_executable(opt_test
    optimize_test.cpp
    const_fold_test.cpp
    cfg_cleanup_test.cpp
    dce_test.cpp
    copy_fusion_test.cpp
    integration_opt_test.cpp)
target_link_libraries(opt_test PRIVATE INT3402E::opt int3402e_options GTest::gtest_main)
gtest_discover_tests(opt_test PROPERTIES TIMEOUT 10)

add_executable(opt_corpus_test corpus_opt_test.cpp)
target_link_libraries(opt_corpus_test PRIVATE
    INT3402E::opt
    INT3402E::sema
    INT3402E::parser
    INT3402E::lexer
    int3402e_options
    GTest::gtest_main)
target_compile_definitions(opt_corpus_test PRIVATE
    INT3402E_CORPUS_DIR="${PROJECT_SOURCE_DIR}/tests/corpus"
    INT3402E_TAC_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/codegen/tac")
gtest_discover_tests(opt_corpus_test PROPERTIES TIMEOUT 10)
