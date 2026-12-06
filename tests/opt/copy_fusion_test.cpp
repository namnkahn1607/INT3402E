#include "opt/optimize.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

#include "ir/tac_interpreter.h"
#include "opt_test_helper.h"

namespace opt {
namespace {

OptimizeOptions PassDOnly(std::optional<std::size_t> bisect_limit = std::nullopt) {
    return OptimizeOptions{
        .enable_const_fold  = false,
        .enable_cfg_cleanup = false,
        .enable_dce         = false,
        .enable_copy_fusion = true,
        .bisect_limit       = bisect_limit,
    };
}

std::string RunAndCheckCopyFusion(std::string_view input) {
    ir::Program program = opt::test::ParseTac(input);
    Optimize(program, PassDOnly());
    return opt::test::FormatTac(program);
}

TEST(CopyFusionTest, FusesSingleUseTempAndVarFromBinaryAndCopy) {
    constexpr auto kInput = R"(a.1 = 2
b.2 = 3
t0 = add a.1 b.2
x.1 = t0
tmp.3 = mul a.1 2
y.4 = tmp.3
t1 = y.4
z.5 = t1
t2 = add x.1 1
x.1 = t2
print x.1
print y.4
print z.5
)";
    constexpr auto kExpected = R"(a.1 = 2
b.2 = 3
x.1 = add a.1 b.2
y.4 = mul a.1 2
z.5 = y.4
x.1 = add x.1 1
print x.1
print y.4
print z.5
)";
    EXPECT_EQ(RunAndCheckCopyFusion(kInput), kExpected);
}

TEST(CopyFusionTest, FusesChainedCopiesInSinglePass) {
    constexpr auto kInput = R"(a.1 = 5
b.1 = 6
t0 = add a.1 b.1
t1 = t0
x.1 = t1
print x.1
)";
    ir::Program    program = opt::test::ParseTac(kInput);
    const auto     stats   = Optimize(program, PassDOnly());
    EXPECT_EQ(stats.rounds, 2U);
    EXPECT_EQ(stats.rewrites_applied, 2U);
    EXPECT_EQ(opt::test::FormatTac(program),
              "a.1 = 5\n"
              "b.1 = 6\n"
              "x.1 = add a.1 b.1\n"
              "print x.1\n");
}

TEST(CopyFusionTest, BlocksFusionWhenMultiUseOrInterveningLabelOrSelfAssign) {
    constexpr auto kInput = R"(a.1 = 1
t0 = add a.1 1
x.1 = t0
print t0
t1 = 0
t1 = add t1 1
x.1 = t1
t2 = add a.1 2
L0:
x.1 = t2
x.1 = add a.1 3
x.1 = x.1
print x.1
)";
    EXPECT_EQ(RunAndCheckCopyFusion(kInput), kInput);
}

TEST(CopyFusionTest, HandlesMultipleDefinitionsOfFusedTemp) {
    constexpr auto kInput = R"(a.1 = 10
t0 = 99
t0 = add a.1 1
x.1 = t0
print x.1
)";
    constexpr auto kExpected = R"(a.1 = 10
t0 = 99
x.1 = add a.1 1
print x.1
)";
    ir::Program    program   = opt::test::ParseTac(kInput);
    Optimize(program, PassDOnly());
    EXPECT_EQ(opt::test::FormatTac(program), kExpected);

    std::ostringstream out;
    const auto         res = ir::InterpretTac(program, out);
    EXPECT_EQ(res.status, ir::InterpretStatus::Ok);
    EXPECT_EQ(out.str(), "11\n");
}

TEST(CopyFusionTest, DistinguishesCollidingVariableTokensAndTemps) {
    constexpr auto kNonColliding = R"(a.0 = 10
a0.0 = add a.0 1
t0 = a0.0
print t0
print a.0
)";
    constexpr auto kExpected = R"(a.0 = 10
t0 = add a.0 1
print t0
print a.0
)";
    EXPECT_EQ(RunAndCheckCopyFusion(kNonColliding), kExpected);

    constexpr auto kMismatchedNames = R"(c.1 = 5
a.0 = add c.1 1
x.1 = a0.0
print a.0
print x.1
)";
    EXPECT_EQ(RunAndCheckCopyFusion(kMismatchedNames), kMismatchedNames);
}

TEST(CopyFusionTest, RespectsBisectLimitMidPassAndPreservesSemantics) {
    constexpr auto kInput = R"(a.1 = 3
b.2 = 4
t0 = add a.1 b.2
t1 = t0
x.3 = t1
t2 = mul x.3 2
y.4 = t2
print y.4
)";
    ir::Program    full   = opt::test::ParseTac(kInput);
    const auto     stats  = Optimize(full, PassDOnly());
    ASSERT_EQ(stats.rewrites_applied, 3U);
    EXPECT_FALSE(stats.hit_bisect_limit);

    for (std::size_t limit = 0; limit <= stats.rewrites_applied + 1; ++limit) {
        ir::Program partial       = opt::test::ParseTac(kInput);
        const auto  partial_stats = Optimize(partial, PassDOnly(limit));
        if (limit < stats.rewrites_applied) {
            EXPECT_TRUE(partial_stats.hit_bisect_limit);
            EXPECT_EQ(partial_stats.rewrites_applied, limit);
        } else {
            EXPECT_FALSE(partial_stats.hit_bisect_limit);
            EXPECT_EQ(partial_stats.rewrites_applied, stats.rewrites_applied);
        }

        std::ostringstream out;
        const auto         res = ir::InterpretTac(partial, out);
        EXPECT_EQ(res.status, ir::InterpretStatus::Ok);
        EXPECT_EQ(out.str(), "14\n");
    }
}

}  // namespace
}  // namespace opt
