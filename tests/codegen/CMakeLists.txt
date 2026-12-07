add_executable(riscv_codegen_test riscv_test.cpp)
target_link_libraries(riscv_codegen_test PRIVATE
    INT3402E::riscv_codegen INT3402E::ir int3402e_options GTest::gtest_main)
gtest_discover_tests(riscv_codegen_test PROPERTIES TIMEOUT 10)

find_package(Python3 QUIET COMPONENTS Interpreter)
find_program(INT3402E_LLVM_MC NAMES llvm-mc)
find_program(INT3402E_LD_LLD NAMES ld.lld)
find_program(INT3402E_QEMU_RISCV32 NAMES qemu-riscv32 qemu-riscv32-static)

if(Python3_Interpreter_FOUND)
    add_test(NAME CompileOutputsCli
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/compile_outputs_cli_test.py"
            "$<TARGET_FILE:int3402e>")
    add_test(NAME ExecuteCli
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/execute_cli_test.py"
            "$<TARGET_FILE:int3402e>")
    set_tests_properties(CompileOutputsCli ExecuteCli PROPERTIES TIMEOUT 15)
endif()

if(Python3_Interpreter_FOUND AND INT3402E_LLVM_MC AND INT3402E_LD_LLD AND INT3402E_QEMU_RISCV32)
    get_filename_component(assembler_dir "${INT3402E_LLVM_MC}" DIRECTORY)
    get_filename_component(linker_dir "${INT3402E_LD_LLD}" DIRECTORY)
    get_filename_component(qemu_dir "${INT3402E_QEMU_RISCV32}" DIRECTORY)
    set(qemu_environment
        "PATH=path_list_prepend:${assembler_dir}"
        "PATH=path_list_prepend:${linker_dir}"
        "PATH=path_list_prepend:${qemu_dir}")
    function(add_qemu_test name)
        add_test(NAME "RiscvQemu.${name}"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/run_qemu.py"
                "$<TARGET_FILE:int3402e>" ${ARGN})
        set_tests_properties("RiscvQemu.${name}" PROPERTIES LABELS qemu TIMEOUT 40
            ENVIRONMENT_MODIFICATION "${qemu_environment}")
    endfunction()

    file(GLOB fixtures CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tac/*.tac")
    foreach(fixture IN LISTS fixtures)
        get_filename_component(name "${fixture}" NAME_WE)
        add_qemu_test("${name}" "${fixture}")
    endforeach()
    add_qemu_test(far_branch)

    file(GLOB_RECURSE source_fixtures CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../corpus/*.cpp")
    foreach(fixture IN LISTS source_fixtures)
        get_filename_component(name "${fixture}" NAME_WE)
        add_qemu_test("source_${name}" "${fixture}")
        add_qemu_test("source_${name}_O1" "${fixture}" --opt O1)
    endforeach()
else()
    message(STATUS "RV32IM execution tests require Python 3, llvm-mc, ld.lld, and qemu-riscv32")
endif()
