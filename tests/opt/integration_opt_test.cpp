#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <sstream>
#include <string>

#include "ir/tac_interpreter.h"
#include "opt/optimize.h"
#include "opt_test_helper.h"

namespace opt {
namespace {

constexpr auto kDocumentedTac = R"(
t0 = mul 2 3
t1 = add 1 t0
x.1 = t1
t2 = ge x.1 7
t3 = eq t2 1
flag.2 = t3
ifFalse flag.2 goto L0
x.3 = 10
print x.3
goto L1
L0:
print 0
L1:
i.4 = 0
L2:
t4 = gt 2 i.4
ifFalse t4 goto L3
L4:
t5 = add x.1 1
x.1 = t5
t6 = eq x.1 8
ifTrue t6 goto L4
t7 = add i.4 1
i.4 = t7
goto L2
L3:
print x.1
)";

TEST(OptimizeIntegrationTest, WorkedExampleMatchesHandComputedOutputAndCounts) {
    constexpr auto    kExpectedO1 = R"(x.1 = 7
print 10
i.4 = 0
L2:
t4 = gt 2 i.4
ifFalse t4 goto L3
L4:
x.1 = add x.1 1
t6 = eq x.1 8
ifTrue t6 goto L4
i.4 = add i.4 1
goto L2
L3:
print x.1
)";
    const ir::Program o0          = opt::test::ParseTac(kDocumentedTac);
    EXPECT_EQ(opt::test::CountNonLabelInstructions(o0), 22U);
    EXPECT_EQ(opt::test::CountLabels(o0), 5U);

    const ir::Program o1 = opt::test::AssertGateAndOptimize(o0);
    EXPECT_EQ(opt::test::FormatTac(o1), kExpectedO1);
    EXPECT_EQ(opt::test::CountNonLabelInstructions(o1), 11U);
    EXPECT_EQ(opt::test::CountLabels(o1), 3U);

    std::ostringstream out_o0;
    std::ostringstream out_o1;
    const auto         res_o0 = ir::InterpretTac(o0, out_o0);
    const auto         res_o1 = ir::InterpretTac(o1, out_o1);
    EXPECT_EQ(out_o1.str(), "10\n10\n");
    EXPECT_LT(res_o1.steps_executed - res_o1.label_steps,
              res_o0.steps_executed - res_o0.label_steps);
}

TEST(OptimizeIntegrationTest, SequentialIfChainsOfLength20And200ReachFixpointWithinBound) {
    const auto build_chain = [](std::size_t length) {
        std::ostringstream tac;
        tac << "x.1 = 0\n";
        for (std::size_t i = 0; i < length; ++i) {
            tac << "t0 = eq x.1 " << i << '\n'
                << "ifFalse t0 goto L" << i << '\n'
                << "x.1 = " << (i + 1) << '\n'
                << "L" << i << ":\n";
        }
        tac << "print x.1\n";
        return opt::test::ParseTac(tac.str());
    };

    for (const std::size_t length : {std::size_t{20}, std::size_t{200}}) {
        SCOPED_TRACE(length);
        const ir::Program o0    = build_chain(length);
        ir::Program       o1    = o0;
        const auto        stats = Optimize(o1);
        EXPECT_GT(stats.rounds, length);
        EXPECT_FALSE(stats.hit_bisect_limit);

        const ir::Program verified = opt::test::AssertGateAndOptimize(o0);
        EXPECT_EQ(verified, o1);
        EXPECT_EQ(opt::test::FormatTac(verified), "print " + std::to_string(length) + "\n");
        EXPECT_EQ(opt::test::CountNonLabelInstructions(verified), 1U);
        EXPECT_EQ(opt::test::CountLabels(verified), 0U);
    }
}

TEST(OptimizeIntegrationTest, SelfCopyInLoopEliminatesDeadDefinitionAfterFusionAndDce) {
    constexpr auto    kInput = R"(x.1 = 42
i.2 = 0
L0:
t0 = add x.1 0
x.1 = t0
i.2 = add i.2 1
print i.2
t1 = gt 3 i.2
ifTrue t1 goto L0
)";
    const ir::Program o0     = opt::test::ParseTac(kInput);
    const ir::Program o1     = opt::test::AssertGateAndOptimize(o0);
    const std::string text   = opt::test::FormatTac(o1);
    EXPECT_EQ(text.find("x.1"), std::string::npos) << text;
    EXPECT_EQ(text,
              "i.2 = 0\n"
              "L0:\n"
              "i.2 = add i.2 1\n"
              "print i.2\n"
              "t1 = gt 3 i.2\n"
              "ifTrue t1 goto L0\n");
}

TEST(OptimizeIntegrationTest, CollidingPlaceIdentitySurvivesFullPipeline) {
    constexpr auto     kInput = R"(a.0 = 10
a0.0 = 20
t0 = 30
ifFalse a.0 goto L0
t1 = add a0.0 1
a0.0 = t1
L0:
t2 = add a.0 a0.0
t3 = add t2 t0
print a.0
print a0.0
print t0
print t3
)";
    const ir::Program  o0     = opt::test::ParseTac(kInput);
    const ir::Program  o1     = opt::test::AssertGateAndOptimize(o0);
    std::ostringstream out;
    const auto         res = ir::InterpretTac(o1, out);
    EXPECT_EQ(res.status, ir::InterpretStatus::Ok);
    EXPECT_EQ(out.str(), "10\n21\n30\n61\n");
}

TEST(OptimizeIntegrationTest, MultipleTempDefinitionsCleanUpAcrossCopyFusionAndDce) {
    constexpr auto    kInput = R"(y.2 = 6
L0:
y.2 = add y.2 1
t9 = gt 8 y.2
ifTrue t9 goto L0
t0 = 99
t0 = add y.2 5
x.1 = t0
print x.1
)";
    const ir::Program o0     = opt::test::ParseTac(kInput);
    const ir::Program o1     = opt::test::AssertGateAndOptimize(o0);
    EXPECT_EQ(opt::test::FormatTac(o1),
              "y.2 = 6\n"
              "L0:\n"
              "y.2 = add y.2 1\n"
              "t9 = gt 8 y.2\n"
              "ifTrue t9 goto L0\n"
              "x.1 = add y.2 5\n"
              "print x.1\n");
}

TEST(OptimizeIntegrationTest, FullPipelineBisectLimitSweepPreservesSemanticsAndWellFormedness) {
    const ir::Program o0    = opt::test::ParseTac(kDocumentedTac);
    ir::Program       full  = o0;
    const auto        stats = Optimize(full);
    ASSERT_GT(stats.rewrites_applied, 1U);
    EXPECT_FALSE(stats.hit_bisect_limit);

    for (std::size_t limit = 0; limit <= stats.rewrites_applied + 1; ++limit) {
        ir::Program partial       = o0;
        const auto  partial_stats = Optimize(partial, {.bisect_limit = limit});
        if (limit < stats.rewrites_applied) {
            EXPECT_TRUE(partial_stats.hit_bisect_limit);
            EXPECT_EQ(partial_stats.rewrites_applied, limit);
        } else {
            EXPECT_FALSE(partial_stats.hit_bisect_limit);
            EXPECT_EQ(partial_stats.rewrites_applied, stats.rewrites_applied);
        }

        std::ostringstream out;
        const auto         res = ir::InterpretTac(partial, out);
        EXPECT_EQ(res.status, ir::InterpretStatus::Ok) << res.message;
        EXPECT_EQ(out.str(), "10\n10\n");
    }
}

TEST(OptimizeIntegrationTest, AblationConfigurationsPreserveSemanticsAndIdempotence) {
    const ir::Program                    o0 = opt::test::ParseTac(kDocumentedTac);
    const std::array<OptimizeOptions, 5> configs{{
        {},
        {.enable_const_fold = false},
        {.enable_cfg_cleanup = false},
        {.enable_dce = false},
        {.enable_copy_fusion = false},
    }};
    for (std::size_t i = 0; i < configs.size(); ++i) {
        SCOPED_TRACE(i);
        (void)opt::test::AssertGateAndOptimize(o0, configs[i]);
    }
}

}  // namespace
}  // namespace opt
