#include "opt/optimize.h"

#include <cstddef>
#include <optional>
#include <type_traits>
#include <variant>

#include "pass_internal.h"

#ifndef NDEBUG
#include <cassert>
#include <sstream>

#include "common/diagnostic.h"
#include "ir/tac_printer.h"
#include "ir/tac_reader.h"
#endif

namespace opt {
namespace detail {

std::optional<ir::Place> AsPlace(const ir::Operand& operand) {
    return std::visit(
        [](const auto& value) -> std::optional<ir::Place> {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, ir::Int>) {
                return std::nullopt;
            } else {
                return ir::Place{value};
            }
        },
        operand);
}

ReadCountMap CountReads(const ir::Program& program) {
    ReadCountMap reads;
    const auto   count_operand = [&reads](const ir::Operand& operand) {
        if (const auto place = AsPlace(operand)) ++reads[*place];
    };

    for (const auto& inst : program.instructions) {
        std::visit(
            [&count_operand](const auto& node) {
                using T = std::decay_t<decltype(node)>;
                if constexpr (std::is_same_v<T, ir::CopyInst>) {
                    count_operand(node.src);
                } else if constexpr (std::is_same_v<T, ir::BinOpInst>) {
                    count_operand(node.lhs);
                    count_operand(node.rhs);
                } else if constexpr (std::is_same_v<T, ir::CondGotoInst> ||
                                     std::is_same_v<T, ir::PrintInst>) {
                    count_operand(node.value);
                }
            },
            inst);
    }
    return reads;
}

bool RunConstFold(ir::Program& /*program*/, RewriteBudget& /*budget*/) { return false; }
bool RunCfgCleanup(ir::Program& /*program*/, RewriteBudget& /*budget*/) { return false; }
bool RunDce(ir::Program& /*program*/, RewriteBudget& /*budget*/) { return false; }
bool RunCopyFusion(ir::Program& /*program*/, RewriteBudget& /*budget*/) { return false; }

}  // namespace detail

namespace {

#ifndef NDEBUG
void ValidateTacRoundTrip(const ir::Program& program) {
    std::ostringstream out;
    ir::PrintTac(program, out);
    common::DiagnosisEngine diag;
    const auto              reparsed = ir::ReadTac(out.str(), diag);
    assert(diag.Collected().empty() && "optimizer emitted malformed TAC");
    assert(reparsed.has_value() && "optimizer output failed TAC validation");
    assert(*reparsed == program && "optimizer output changed under TAC round-trip");
}
#endif

}  // namespace

OptimizeStats Optimize(ir::Program& program, OptimizeOptions options) {
#ifndef NDEBUG
    // Every rewrite decreases Phi = I + B + N <= 4 * initial_items (docs/optimization.md
    // Section 6.5).
    const std::size_t bound = 4 * program.instructions.size() + 1;
#endif

    detail::RewriteBudget budget{options.bisect_limit};
    OptimizeStats         stats{};

    const auto run_pass = [&](bool  enabled, bool (*pass)(ir::Program&, detail::RewriteBudget&),
                              bool& changed) {
        if (!enabled || budget.Stopped()) return;
        changed |= pass(program, budget);
#ifndef NDEBUG
        ValidateTacRoundTrip(program);
#endif
    };

    for (std::size_t round = 1;; ++round) {
#ifndef NDEBUG
        assert(round <= bound && "optimizer exceeded theoretical round bound");
#endif
        stats.rounds = round;
        bool changed = false;

        run_pass(options.enable_const_fold, detail::RunConstFold, changed);
        run_pass(options.enable_cfg_cleanup, detail::RunCfgCleanup, changed);
        run_pass(options.enable_dce, detail::RunDce, changed);
        run_pass(options.enable_copy_fusion, detail::RunCopyFusion, changed);

        if (!changed || budget.Stopped()) break;
    }

    stats.rewrites_applied = budget.Applied();
    stats.hit_bisect_limit = budget.Stopped();
    return stats;
}

}  // namespace opt
