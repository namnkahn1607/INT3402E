add_module(opt
    SOURCES optimize.cpp const_fold.cpp cfg_cleanup.cpp
    DEPS_PUBLIC INT3402E::ir)
