#include <utility>
#include <variant>
#include <vector>

#include "pass_internal.h"

namespace opt::detail {

namespace {

const ir::Place* GetPureDst(const ir::Instruction& inst) {
    if (const auto* copy = std::get_if<ir::CopyInst>(&inst)) return &copy->dst;
    if (const auto* binop = std::get_if<ir::BinOpInst>(&inst)) return &binop->dst;
    return nullptr;
}

}  // namespace

bool RunDce(ir::Program& program, RewriteBudget& budget) {
    bool any_changed = false;

    while (!budget.Stopped()) {
        const ReadCountMap           reads = CountReads(program);
        std::vector<ir::Instruction> out;
        out.reserve(program.instructions.size());
        bool round_changed = false;

        for (auto& inst : program.instructions) {
            if (const auto* dst = GetPureDst(inst);
                dst && !reads.contains(*dst) && !budget.Stopped() && budget.TryConsume()) {
                round_changed = true;
                continue;
            }
            out.push_back(std::move(inst));
        }

        program.instructions = std::move(out);
        any_changed |= round_changed;
        if (!round_changed) break;
    }

    return any_changed;
}

}  // namespace opt::detail
