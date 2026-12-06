#pragma once

#include <iosfwd>

#include "ir/tac.h"

namespace ir {

// Writes a well-formed TAC program in the canonical textual format.
void PrintTac(const Program& program, std::ostream& out);

}  // namespace ir
