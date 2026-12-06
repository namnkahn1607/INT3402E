#include "ir/tac_eval.h"

#include <cstdint>
#include <cstdlib>
#include <iostream>

namespace ir {
namespace {

// Internal compiler error.
[[noreturn]] void Ice(const char* message) {
    std::cerr << "ICE: " << message << '\n';
    std::abort();
}

}  // namespace

std::int32_t EvalBinOp(BinOp op, std::int32_t lhs, std::int32_t rhs) {
    switch (op) {
        case BinOp::Add:
            return static_cast<std::int32_t>(static_cast<std::uint32_t>(lhs) +
                                             static_cast<std::uint32_t>(rhs));
        case BinOp::Mul:
            return static_cast<std::int32_t>(static_cast<std::uint32_t>(lhs) *
                                             static_cast<std::uint32_t>(rhs));
        case BinOp::Eq: return lhs == rhs ? 1 : 0;
        case BinOp::Gt: return lhs > rhs ? 1 : 0;
        case BinOp::Ge: return lhs >= rhs ? 1 : 0;
    }
    Ice("unhandled BinOp in TAC evaluation");
}

bool ShouldBranch(BranchCond cond, std::int32_t value) {
    switch (cond) {
        case BranchCond::IfFalse: return value == 0;
        case BranchCond::IfTrue: return value != 0;
    }
    Ice("unhandled BranchCond in TAC evaluation");
}

}  // namespace ir
