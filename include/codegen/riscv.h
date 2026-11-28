#pragma once

#include <iosfwd>

#include "ir/tac.h"

namespace codegen {
// Writes a standalone Linux RV32IM assembly file for a well-formed TAC program.
void GenerateRiscv(const ir::Program& program, std::ostream& out);
}  // namespace codegen
