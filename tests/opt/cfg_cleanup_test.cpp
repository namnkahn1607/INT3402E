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

OptimizeOptions PassBOnly(std::optional<std::size_t> bisect_limit = std::nullopt) {
    return OptimizeOptions{
        .enable_const_fold  = false,
        .enable_cfg_cleanup = true,
        .enable_dce         = false,
        .enable_copy_fusion = false,
        .bisect_limit       = bisect_limit,
    };
}

std::string RunAndCheckCfgCleanup(std::string_view input) {
    ir::Program program = opt::test::ParseTac(input);
    Optimize(program, PassBOnly());
    return opt::test::FormatTac(program);
}

TEST(CfgCleanupTest, RemovesUnreachableCodeUpToNextLabelAndToProgramEnd) {
    constexpr auto kInput = R"(goto L0
x.1 = 10
print x.1
L0:
print 1
goto L1
L1:
print 2
goto L2
L2:
print 3
goto L3
print 99
L3:
print 4
)";
    // After L3:, test trailing unreachable code with no following label.
    constexpr auto kTrailingInput = R"(goto L0
print 99
L0:
print 1
goto L0
print 88
)";
    EXPECT_EQ(RunAndCheckCfgCleanup(kInput),
              "print 1\n"
              "print 2\n"
              "print 3\n"
              "print 4\n");
    EXPECT_EQ(RunAndCheckCfgCleanup(kTrailingInput),
              "L0:\n"
              "print 1\n"
              "goto L0\n");
}

TEST(CfgCleanupTest, DeletesJumpToNextAndCascadingUnreferencedLabels) {
    constexpr auto kCascading = R"(goto L1
L0:
print 0
L1:
print 1
)";
    EXPECT_EQ(RunAndCheckCfgCleanup(kCascading), "print 1\n");

    constexpr auto kBlockedByReferencedLabel = R"(ifFalse c.1 goto L0
goto L1
L0:
L1:
print 1
)";
    EXPECT_EQ(RunAndCheckCfgCleanup(kBlockedByReferencedLabel), kBlockedByReferencedLabel);
}

TEST(CfgCleanupTest, DeletesUnreferencedTrailingLabelAndPreservesReferencedTrailingLabel) {
    constexpr auto kUnreferencedTrailing = R"(print 1
L0:
)";
    EXPECT_EQ(RunAndCheckCfgCleanup(kUnreferencedTrailing), "print 1\n");

    constexpr auto kReferencedTrailing = R"(ifFalse c.1 goto L0
print 1
L0:
)";
    EXPECT_EQ(RunAndCheckCfgCleanup(kReferencedTrailing), kReferencedTrailing);
}

TEST(CfgCleanupTest, PreservesCyclesAndUnreachableCycles) {
    constexpr auto kSelfLoop = R"(L0:
goto L0
)";
    EXPECT_EQ(RunAndCheckCfgCleanup(kSelfLoop), kSelfLoop);

    constexpr auto kBypassedCycle = R"(goto L1
L0:
goto L0
L1:
print 1
)";
    EXPECT_EQ(RunAndCheckCfgCleanup(kBypassedCycle), kBypassedCycle);
}

TEST(CfgCleanupTest, IteratesLocalFixpointWhenDeletingUnreachableBranchFreesAnotherLabel) {
    constexpr auto kInput  = R"(goto L2
ifFalse c.1 goto L0
L0:
print 1
goto L2
L1:
print 2
L2:
print 3
)";
    ir::Program    program = opt::test::ParseTac(kInput);
    const auto     stats   = Optimize(program, PassBOnly());
    EXPECT_EQ(stats.rounds, 2U);
    EXPECT_EQ(opt::test::FormatTac(program), "print 3\n");
}

TEST(CfgCleanupTest, RespectsBisectLimitMidPassAndPreservesSemantics) {
    constexpr auto kInput = R"(c.1 = 1
goto L2
ifFalse c.1 goto L0
L0:
print 1
goto L2
L1:
print 2
L2:
print 3
)";
    ir::Program    full   = opt::test::ParseTac(kInput);
    const auto     stats  = Optimize(full, PassBOnly());
    ASSERT_GT(stats.rewrites_applied, 1U);
    EXPECT_FALSE(stats.hit_bisect_limit);
    EXPECT_EQ(opt::test::FormatTac(full), "c.1 = 1\nprint 3\n");

    for (std::size_t limit = 0; limit <= stats.rewrites_applied + 1; ++limit) {
        ir::Program partial       = opt::test::ParseTac(kInput);
        const auto  partial_stats = Optimize(partial, PassBOnly(limit));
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
        EXPECT_EQ(out.str(), "3\n");
    }
}

}  // namespace
}  // namespace opt
