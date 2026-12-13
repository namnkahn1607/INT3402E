#include <utility>
#include <variant>
#include <vector>

#include "pass_internal.h"

namespace opt::detail {

namespace {

ir::Place* GetPureDst(ir::Instruction& inst) {
    if (auto* copy = std::get_if<ir::CopyInst>(&inst)) return &copy->dst;
    if (auto* binop = std::get_if<ir::BinOpInst>(&inst)) return &binop->dst;
    return nullptr;
}

}  // namespace

bool RunCopyFusion(ir::Program& program, RewriteBudget& budget) {
    ReadCountMap                 reads = CountReads(program);
    std::vector<ir::Instruction> out;
    out.reserve(program.instructions.size());
    bool changed = false;

    for (auto& inst : program.instructions) {
        if (!budget.Stopped() && !out.empty()) {
            if (const auto* copy = std::get_if<ir::CopyInst>(&inst)) {
                const auto src_place = AsPlace(copy->src);
                if (ir::Place* prev_dst = GetPureDst(out.back());
                    prev_dst && src_place && *src_place == *prev_dst && copy->dst != *prev_dst) {
                    const auto it = reads.find(*prev_dst);
                    if (it != reads.end() && it->second == 1 && budget.TryConsume()) {
                        it->second = 0;
                        *prev_dst  = copy->dst;
                        changed    = true;
                        continue;
                    }
                }
            }
        }
        out.push_back(std::move(inst));
    }

    program.instructions = std::move(out);
    return changed;
}

}  // namespace opt::detail
