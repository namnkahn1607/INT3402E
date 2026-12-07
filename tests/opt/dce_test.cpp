#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

#include "ir/tac_interpreter.h"
#include "opt/optimize.h"
#include "opt_test_helper.h"

namespace opt {
namespace {

OptimizeOptions PassCOnly(std::optional<std::size_t> bisect_limit = std::nullopt) {
    return OptimizeOptions{
        .enable_const_fold  = false,
        .enable_cfg_cleanup = false,
        .enable_dce         = true,
        .enable_copy_fusion = false,
        .bisect_limit       = bisect_limit,
    };
}

std::string RunAndCheckDce(std::string_view input) {
    ir::Program program = opt::test::ParseTac(input);
    Optimize(program, PassCOnly());
    return opt::test::FormatTac(program);
}

TEST(DceTest, EliminatesCascadingDeadChainsToFixpoint) {
    constexpr auto kInput  = R"(live.1 = 7
a.1 = 1
b.2 = add a.1 2
c.3 = mul b.2 a.1
print live.1
)";
    ir::Program    program = opt::test::ParseTac(kInput);
    const auto     stats   = Optimize(program, PassCOnly());
    EXPECT_EQ(stats.rounds, 2U);
    EXPECT_EQ(stats.rewrites_applied, 3U);
    EXPECT_EQ(opt::test::FormatTac(program),
              "live.1 = 7\n"
              "print live.1\n");
}

TEST(DceTest, EliminatesUnreadMultiDefsAndPreservesFlowInsensitiveReadDefs) {
    constexpr auto kInput    = R"(dead.1 = 1
dead.1 = 2
y.2 = 10
y.2 = 20
print y.2
)";
    constexpr auto kExpected = R"(y.2 = 10
y.2 = 20
print y.2
)";
    EXPECT_EQ(RunAndCheckDce(kInput), kExpected);
}

TEST(DceTest, PreservesPrintCondGotoOperandsAndLabels) {
    constexpr auto kInput    = R"(flag.1 = 1
val.2 = 42
dead.3 = 99
ifFalse flag.1 goto L0
print val.2
goto L1
L0:
print 0
L1:
)";
    constexpr auto kExpected = R"(flag.1 = 1
val.2 = 42
ifFalse flag.1 goto L0
print val.2
goto L1
L0:
print 0
L1:
)";
    EXPECT_EQ(RunAndCheckDce(kInput), kExpected);
}

TEST(DceTest, PreservesSelfReferencingDeadCycle) {
    constexpr auto kInput = R"(i.4 = 0
i.4 = add i.4 1
print 7
)";
    EXPECT_EQ(RunAndCheckDce(kInput), kInput);
}

TEST(DceTest, DistinguishesCollidingVariableTokensAndTemps) {
    constexpr auto kInput    = R"(a.0 = 1
a0.0 = 2
t0 = 3
print a0.0
)";
    constexpr auto kExpected = R"(a0.0 = 2
print a0.0
)";
    EXPECT_EQ(RunAndCheckDce(kInput), kExpected);
}

TEST(DceTest, RespectsBisectLimitMidPassAndPreservesSemantics) {
    constexpr auto kInput = R"(live.1 = 7
a.1 = 1
b.2 = add a.1 2
c.3 = mul b.2 a.1
d.4 = add live.1 1
print live.1
)";
    ir::Program    full   = opt::test::ParseTac(kInput);
    const auto     stats  = Optimize(full, PassCOnly());
    ASSERT_EQ(stats.rewrites_applied, 4U);
    EXPECT_FALSE(stats.hit_bisect_limit);

    for (std::size_t limit = 0; limit <= stats.rewrites_applied + 1; ++limit) {
        ir::Program partial       = opt::test::ParseTac(kInput);
        const auto  partial_stats = Optimize(partial, PassCOnly(limit));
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
        EXPECT_EQ(out.str(), "7\n");
    }
}

}  // namespace
}  // namespace opt
