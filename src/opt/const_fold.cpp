#include <cstdint>
#include <optional>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "ir/tac_eval.h"
#include "pass_internal.h"

namespace opt::detail {

namespace {

using ConstMap = std::unordered_map<ir::Place, std::int32_t, PlaceHash>;

std::optional<std::int32_t> AsInt(const ir::Operand& operand) {
    if (const auto* literal = std::get_if<ir::Int>(&operand)) return literal->value;
    return std::nullopt;
}

bool IsSelfCopy(const ir::Place& dst, const ir::Operand& src) {
    const auto src_place = AsPlace(src);
    return src_place.has_value() && *src_place == dst;
}

// Returns the surviving operand for `add x 0`, `add 0 x`, `mul x 1`, `mul 1 x`.
std::optional<ir::Operand> MatchIdentityCopy(const ir::BinOpInst& inst) {
    if (inst.op == ir::BinOp::Add) {
        if (AsInt(inst.rhs) == 0) return inst.lhs;
        if (AsInt(inst.lhs) == 0) return inst.rhs;
    } else if (inst.op == ir::BinOp::Mul) {
        if (AsInt(inst.rhs) == 1) return inst.lhs;
        if (AsInt(inst.lhs) == 1) return inst.rhs;
    }
    return std::nullopt;
}

// Returns the folded constant for `mul x 0`, `mul 0 x`, `eq x x`, `gt x x`, `ge x x`.
std::optional<std::int32_t> MatchIdentityConst(const ir::BinOpInst& inst) {
    if (inst.op == ir::BinOp::Mul && (AsInt(inst.lhs) == 0 || AsInt(inst.rhs) == 0)) {
        return 0;
    }
    const auto lhs_place = AsPlace(inst.lhs);
    const auto rhs_place = AsPlace(inst.rhs);
    if (!lhs_place || !rhs_place || *lhs_place != *rhs_place) return std::nullopt;

    switch (inst.op) {
        case ir::BinOp::Eq: return 1;
        case ir::BinOp::Gt: return 0;
        case ir::BinOp::Ge: return 1;
        case ir::BinOp::Add:
        case ir::BinOp::Mul: return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace

bool RunConstFold(ir::Program& program, RewriteBudget& budget) {
    ConstMap                     constants;
    std::vector<ir::Instruction> out;
    out.reserve(program.instructions.size());
    bool changed = false;

    const auto try_substitute = [&](ir::Operand& operand) {
        if (budget.Stopped()) return;
        const auto place = AsPlace(operand);
        if (!place) return;
        const auto it = constants.find(*place);
        if (it == constants.end()) return;
        if (!budget.TryConsume()) return;
        operand = ir::Int{it->second};
        changed = true;
    };

    for (auto& raw_inst : program.instructions) {
        if (budget.Stopped()) {
            out.push_back(std::move(raw_inst));
            continue;
        }

        std::visit(
            [&](auto& inst) {
                using T = std::decay_t<decltype(inst)>;
                if constexpr (std::is_same_v<T, ir::LabelInst>) {
                    // Any label may be entered from outside the fallthrough path.
                    constants.clear();
                    out.push_back(std::move(inst));
                } else if constexpr (std::is_same_v<T, ir::GotoInst>) {
                    out.push_back(std::move(inst));
                } else if constexpr (std::is_same_v<T, ir::PrintInst>) {
                    try_substitute(inst.value);
                    out.push_back(std::move(inst));
                } else if constexpr (std::is_same_v<T, ir::CopyInst>) {
                    try_substitute(inst.src);
                    if (!budget.Stopped() && IsSelfCopy(inst.dst, inst.src) &&
                        budget.TryConsume()) {
                        changed = true;
                        return;
                    }
                    if (const auto lit = AsInt(inst.src)) {
                        constants[inst.dst] = *lit;
                    } else {
                        constants.erase(inst.dst);
                    }
                    out.push_back(std::move(inst));
                } else if constexpr (std::is_same_v<T, ir::BinOpInst>) {
                    try_substitute(inst.lhs);
                    try_substitute(inst.rhs);

                    if (!budget.Stopped()) {
                        std::optional<std::int32_t> folded_const;
                        const auto                  lhs_int = AsInt(inst.lhs);
                        const auto                  rhs_int = AsInt(inst.rhs);
                        if (lhs_int && rhs_int) {
                            folded_const = ir::EvalBinOp(inst.op, *lhs_int, *rhs_int);
                        } else {
                            folded_const = MatchIdentityConst(inst);
                        }

                        if (folded_const && budget.TryConsume()) {
                            changed             = true;
                            constants[inst.dst] = *folded_const;
                            out.emplace_back(
                                ir::CopyInst{.dst = inst.dst, .src = ir::Int{*folded_const}});
                            return;
                        }

                        if (const auto copy_src = MatchIdentityCopy(inst);
                            copy_src && budget.TryConsume()) {
                            changed = true;
                            if (!budget.Stopped() && IsSelfCopy(inst.dst, *copy_src) &&
                                budget.TryConsume()) {
                                return;
                            }
                            constants.erase(inst.dst);
                            out.emplace_back(ir::CopyInst{.dst = inst.dst, .src = *copy_src});
                            return;
                        }
                    }

                    constants.erase(inst.dst);
                    out.push_back(std::move(inst));
                } else if constexpr (std::is_same_v<T, ir::CondGotoInst>) {
                    try_substitute(inst.value);
                    if (!budget.Stopped()) {
                        if (const auto lit = AsInt(inst.value); lit && budget.TryConsume()) {
                            changed = true;
                            if (ir::ShouldBranch(inst.cond, *lit)) {
                                out.emplace_back(ir::GotoInst{.target = inst.target});
                            }
                            return;
                        }
                    }
                    out.push_back(std::move(inst));
                }
            },
            raw_inst);
    }

    program.instructions = std::move(out);
    return changed;
}

}  // namespace opt::detail
