#pragma once

#include <cstdint>
#include <iosfwd>

#include "ir/tac.h"

namespace codegen {

enum class AssemblyFormat : std::uint8_t { Standalone, Fragment };

// Fragment omits the Linux entry point, exit sequence, and runtime definitions.
void GenerateRiscv(const ir::Program& program, std::ostream& out,
                   AssemblyFormat format = AssemblyFormat::Standalone);

}  // namespace codegen
