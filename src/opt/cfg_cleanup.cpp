#include "pass_internal.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace opt::detail {
namespace {

bool RemoveUnreferencedLabels(ir::Program& program, RewriteBudget& budget) {
    if (budget.Stopped()) return false;

    std::unordered_set<std::uint32_t> referenced;
    for (const auto& inst : program.instructions) {
        std::visit(
            [&referenced](const auto& node) {
                using T = std::decay_t<decltype(node)>;
                if constexpr (std::is_same_v<T, ir::GotoInst> ||
                                     std::is_same_v<T, ir::CondGotoInst>) {
                    referenced.insert(node.target.id);
                }
            },
            inst);
    }

    std::vector<ir::Instruction> out;
    out.reserve(program.instructions.size());
    bool changed = false;

    for (auto& inst : program.instructions) {
        if (const auto* label = std::get_if<ir::LabelInst>(&inst);
            label && !referenced.contains(label->label.id) && !budget.Stopped() &&
            budget.TryConsume()) {
            changed = true;
            continue;
        }
        out.push_back(std::move(inst));
    }

    program.instructions = std::move(out);
    return changed;
}

bool RemoveUnreachableCode(ir::Program& program, RewriteBudget& budget) {
    if (budget.Stopped()) return false;

    std::vector<ir::Instruction> out;
    out.reserve(program.instructions.size());
    bool unreachable = false;
    bool changed     = false;

    for (auto& inst : program.instructions) {
        if (std::holds_alternative<ir::LabelInst>(inst)) {
            unreachable = false;
            out.push_back(std::move(inst));
            continue;
        }
        if (unreachable) {
            if (!budget.Stopped() && budget.TryConsume()) {
                changed = true;
                continue;
            }
            out.push_back(std::move(inst));
            continue;
        }
        if (std::holds_alternative<ir::GotoInst>(inst)) unreachable = true;
        out.push_back(std::move(inst));
    }

    program.instructions = std::move(out);
    return changed;
}

bool RemoveJumpToNext(ir::Program& program, RewriteBudget& budget) {
    if (budget.Stopped()) return false;

    std::vector<ir::Instruction> out;
    out.reserve(program.instructions.size());
    bool              changed = false;
    const std::size_t count   = program.instructions.size();

    for (std::size_t i = 0; i < count; ++i) {
        if (!budget.Stopped() && i + 1 < count) {
            const auto* goto_inst  = std::get_if<ir::GotoInst>(&program.instructions[i]);
            const auto* next_label = std::get_if<ir::LabelInst>(&program.instructions[i + 1]);
            if (goto_inst && next_label && goto_inst->target == next_label->label &&
                budget.TryConsume()) {
                changed = true;
                continue;
            }
        }
        out.push_back(std::move(program.instructions[i]));
    }

    program.instructions = std::move(out);
    return changed;
}

}  // namespace

bool RunCfgCleanup(ir::Program& program, RewriteBudget& budget) {
    bool any_changed = false;
    while (!budget.Stopped()) {
        bool round_changed = false;
        round_changed |= RemoveUnreferencedLabels(program, budget);
        round_changed |= RemoveUnreachableCode(program, budget);
        round_changed |= RemoveJumpToNext(program, budget);
        round_changed |= RemoveUnreferencedLabels(program, budget);
        any_changed |= round_changed;
        if (!round_changed) break;
    }
    return any_changed;
}

}  // namespace opt::detail
