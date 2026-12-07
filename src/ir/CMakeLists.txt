add_module(ir
    SOURCES tac_eval.cpp tac_reader.cpp tac_printer.cpp tac_interpreter.cpp lowering.cpp
    DEPS_PUBLIC INT3402E::common INT3402E::ast)
