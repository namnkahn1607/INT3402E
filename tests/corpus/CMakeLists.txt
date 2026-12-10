find_package(Python3 QUIET COMPONENTS Interpreter)
find_program(INT3402E_GXX NAMES g++)

if(Python3_Interpreter_FOUND AND INT3402E_GXX)
    file(GLOB_RECURSE fixtures CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
    foreach(fixture IN LISTS fixtures)
        get_filename_component(name "${fixture}" NAME_WE)
        add_test(NAME "SourceOracle.${name}"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/run_gpp.py"
                "${INT3402E_GXX}" "${fixture}")
        set_tests_properties("SourceOracle.${name}" PROPERTIES LABELS oracle TIMEOUT 25)
    endforeach()
else()
    message(STATUS "C/C++ subset source oracle tests require Python 3 and g++")
endif()
