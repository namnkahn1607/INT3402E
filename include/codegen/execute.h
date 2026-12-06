#pragma once

#include <iosfwd>

#include "ir/tac.h"

namespace codegen {

// Assembles, links and runs a well-formed TAC program. The guest inherits stdio.
[[nodiscard]] int ExecuteRiscv(const ir::Program& program, std::ostream& errors);

}  // namespace codegen
