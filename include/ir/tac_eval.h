#pragma once

#include <cstdint>

#include "ir/tac.h"

namespace ir {

[[nodiscard]] std::int32_t EvalBinOp(BinOp op, std::int32_t lhs, std::int32_t rhs);
[[nodiscard]] bool         ShouldBranch(BranchCond cond, std::int32_t value);

}  // namespace ir
