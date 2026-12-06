add_executable(opt_test optimize_test.cpp)
target_link_libraries(opt_test PRIVATE INT3402E::opt int3402e_options GTest::gtest_main)
gtest_discover_tests(opt_test PROPERTIES TIMEOUT 10)
