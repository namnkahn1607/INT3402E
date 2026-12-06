add_module(opt
    SOURCES optimize.cpp const_fold.cpp cfg_cleanup.cpp dce.cpp copy_fusion.cpp
    DEPS_PUBLIC INT3402E::ir)
