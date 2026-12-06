#include "opt/optimize.h"

#include <gtest/gtest.h>

#include "opt_test_helper.h"

namespace opt {
namespace {

TEST(OptimizeDriverTest, EmptyProgramReachesFixpointInOneRound) {
    ir::Program program;
    const auto  stats = Optimize(program);

    EXPECT_EQ(stats.rounds, 1U);
    EXPECT_EQ(stats.rewrites_applied, 0U);
    EXPECT_FALSE(stats.hit_bisect_limit);
    EXPECT_TRUE(program.instructions.empty());
}

TEST(OptimizeDriverTest, PreservesValidProgramAndIsIdempotentWithAllPassesDisabled) {
    constexpr auto kSource = R"(a.0 = -2147483648
a0.0 = a.0
t0 = add a0.0 1
L0:
ifFalse t0 goto L1
print a.0
L1:
)";
    ir::Program    program = opt::test::ParseTac(kSource);
    const auto     initial = program;

    const OptimizeOptions disabled{
        .enable_const_fold  = false,
        .enable_cfg_cleanup = false,
        .enable_dce         = false,
        .enable_copy_fusion = false,
    };

    const auto first = Optimize(program, disabled);
    EXPECT_EQ(first.rounds, 1U);
    EXPECT_EQ(first.rewrites_applied, 0U);
    EXPECT_FALSE(first.hit_bisect_limit);
    EXPECT_EQ(program, initial);
    EXPECT_EQ(opt::test::FormatTac(program), kSource);
    EXPECT_EQ(opt::test::CountLabels(program), 2U);
    EXPECT_EQ(opt::test::CountNonLabelInstructions(program), 5U);

    const auto second = Optimize(program, disabled);
    EXPECT_EQ(second.rounds, 1U);
    EXPECT_EQ(second.rewrites_applied, 0U);
    EXPECT_FALSE(second.hit_bisect_limit);
    EXPECT_EQ(program, initial);
}

TEST(OptimizeDriverTest, ZeroBisectLimitOnNoOpProgramDoesNotMarkStopped) {
    ir::Program empty;
    const auto  empty_stats = Optimize(empty, {.bisect_limit = 0});
    EXPECT_EQ(empty_stats.rounds, 1U);
    EXPECT_EQ(empty_stats.rewrites_applied, 0U);
    EXPECT_FALSE(empty_stats.hit_bisect_limit);

    ir::Program           program = opt::test::ParseTac("x.1 = 1\nprint x.1\n");
    const OptimizeOptions no_ops{
        .enable_const_fold  = false,
        .enable_cfg_cleanup = false,
        .enable_dce         = false,
        .enable_copy_fusion = false,
        .bisect_limit       = 0,
    };
    const auto stats = Optimize(program, no_ops);
    EXPECT_EQ(stats.rounds, 1U);
    EXPECT_EQ(stats.rewrites_applied, 0U);
    EXPECT_FALSE(stats.hit_bisect_limit);
}

}  // namespace
}  // namespace opt
