add_executable(riscv_codegen_test riscv_test.cpp)
target_link_libraries(riscv_codegen_test PRIVATE
    INT3402E::riscv_codegen INT3402E::ir int3402e_options GTest::gtest_main)
gtest_discover_tests(riscv_codegen_test PROPERTIES TIMEOUT 10)
