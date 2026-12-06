#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>

#include "common/diagnostic.h"
#include "ir/tac.h"
#include "ir/tac_interpreter.h"
#include "ir/tac_printer.h"
#include "ir/tac_reader.h"
#include "opt/optimize.h"

namespace opt::test {

inline ir::Program ParseTac(std::string_view text) {
    common::DiagnosisEngine diag;
    const auto              program = ir::ReadTac(text, diag);
    EXPECT_TRUE(diag.Collected().empty());
    EXPECT_TRUE(program.has_value());
    return program.value_or(ir::Program{});
}

inline std::string FormatTac(const ir::Program& program) {
    std::ostringstream out;
    ir::PrintTac(program, out);
    return out.str();
}

inline std::size_t CountLabels(const ir::Program& program) {
    return static_cast<std::size_t>(std::ranges::count_if(
        program.instructions,
        [](const auto& inst) { return std::holds_alternative<ir::LabelInst>(inst); }));
}

inline std::size_t CountNonLabelInstructions(const ir::Program& program) {
    return program.instructions.size() - CountLabels(program);
}

inline void AssertPostcondition4(const ir::Program& program) {
    for (const auto& inst : program.instructions) {
        if (const auto* cond = std::get_if<ir::CondGotoInst>(&inst)) {
            EXPECT_FALSE(std::holds_alternative<ir::Int>(cond->value)) << FormatTac(program);
        } else if (const auto* binop = std::get_if<ir::BinOpInst>(&inst)) {
            const bool both_literals = std::holds_alternative<ir::Int>(binop->lhs) &&
                                       std::holds_alternative<ir::Int>(binop->rhs);
            EXPECT_FALSE(both_literals) << FormatTac(program);
        }
    }
}

inline void AssertIdempotent(const ir::Program& program, OptimizeOptions options = {}) {
    ir::Program copy  = program;
    const auto  stats = Optimize(copy, options);
    EXPECT_EQ(stats.rounds, 1U);
    EXPECT_EQ(stats.rewrites_applied, 0U);
    EXPECT_FALSE(stats.hit_bisect_limit);
    EXPECT_EQ(copy, program);
}

inline ir::Program AssertGateAndOptimize(const ir::Program& o0, OptimizeOptions options = {}) {
    std::ostringstream out_o0;
    const auto         res_o0 = ir::InterpretTac(o0, out_o0);
    EXPECT_TRUE(res_o0.status == ir::InterpretStatus::Ok ||
                res_o0.status == ir::InterpretStatus::StepLimitExceeded)
        << res_o0.message;

    ir::Program o1    = o0;
    const auto  stats = Optimize(o1, options);
    EXPECT_FALSE(stats.hit_bisect_limit);
    if (options.enable_const_fold) AssertPostcondition4(o1);
    AssertIdempotent(o1, options);

    EXPECT_LE(CountNonLabelInstructions(o1), CountNonLabelInstructions(o0));
    EXPECT_LE(o1.instructions.size(), o0.instructions.size());

    std::ostringstream out_o1;
    const auto         res_o1 = ir::InterpretTac(o1, out_o1);
    EXPECT_EQ(res_o1.status, res_o0.status) << res_o1.message;
    EXPECT_EQ(out_o1.str(), out_o0.str());
    EXPECT_LE(res_o1.steps_executed, res_o0.steps_executed);
    EXPECT_LE(res_o1.steps_executed - res_o1.label_steps,
              res_o0.steps_executed - res_o0.label_steps);
    return o1;
}

}  // namespace opt::test
