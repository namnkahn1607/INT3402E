add_subdirectory(common)
add_subdirectory(lexer)
add_subdirectory(ast)
add_subdirectory(parser)
add_subdirectory(sema)
add_subdirectory(ir)
add_subdirectory(opt)
add_subdirectory(codegen)

add_executable(int3402e main.cpp common/compilation_outputs.cpp)
target_link_libraries(int3402e
    PRIVATE INT3402E::lexer INT3402E::ast INT3402E::parser INT3402E::sema
        INT3402E::ir INT3402E::opt INT3402E::riscv_codegen int3402e_options)

set_target_properties(int3402e PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
install(TARGETS int3402e RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
