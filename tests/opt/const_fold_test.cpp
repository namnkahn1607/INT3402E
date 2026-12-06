#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <sstream>
#include <string_view>

#include "ir/tac_interpreter.h"
#include "opt/optimize.h"
#include "opt_test_helper.h"

namespace opt {
namespace {

OptimizeOptions PassAOnly(std::optional<std::size_t> bisect_limit = std::nullopt) {
    return OptimizeOptions{
        .enable_const_fold  = true,
        .enable_cfg_cleanup = false,
        .enable_dce         = false,
        .enable_copy_fusion = false,
        .bisect_limit       = bisect_limit,
    };
}

std::string RunAndCheckConstFold(std::string_view input) {
    ir::Program program = opt::test::ParseTac(input);
    Optimize(program, PassAOnly());
    return opt::test::FormatTac(program);
}

TEST(ConstFoldTest, PropagatesAndFoldsAllBinaryOpsIncludingWraparound) {
    constexpr auto kInput    = R"(x.1 = 2147483647
t0 = add x.1 1
t1 = mul 65536 65536
t2 = eq t1 0
t3 = gt 10 -5
t4 = gt -5 10
t5 = ge -2147483648 -2147483648
t6 = ge -2147483648 2147483647
print t0
print t1
print t2
print t3
print t4
print t5
print t6
)";
    constexpr auto kExpected = R"(x.1 = 2147483647
t0 = -2147483648
t1 = 0
t2 = 1
t3 = 1
t4 = 0
t5 = 1
t6 = 0
print -2147483648
print 0
print 1
print 1
print 0
print 1
print 0
)";
    EXPECT_EQ(RunAndCheckConstFold(kInput), kExpected);
}

TEST(ConstFoldTest, AppliesAlgebraicIdentitiesWithoutSwappingComparisons) {
    constexpr auto kInput    = R"(t0 = add x.1 0
t1 = add 0 y.2
t2 = mul x.1 1
t3 = mul 1 y.2
t4 = mul x.1 0
t5 = mul 0 y.2
t6 = eq x.1 x.1
t7 = gt x.1 x.1
t8 = ge x.1 x.1
t9 = gt 0 x.1
t10 = gt x.1 0
t11 = ge 0 x.1
t12 = ge x.1 0
t13 = eq x.1 y.2
print t4
print t6
print t7
print t8
)";
    constexpr auto kExpected = R"(t0 = x.1
t1 = y.2
t2 = x.1
t3 = y.2
t4 = 0
t5 = 0
t6 = 1
t7 = 0
t8 = 1
t9 = gt 0 x.1
t10 = gt x.1 0
t11 = ge 0 x.1
t12 = ge x.1 0
t13 = eq x.1 y.2
print 0
print 1
print 0
print 1
)";
    EXPECT_EQ(RunAndCheckConstFold(kInput), kExpected);
}

TEST(ConstFoldTest, DeletesSelfCopiesDirectlyAndAfterIdentityFold) {
    constexpr auto kInput    = R"(x.1 = x.1
x.1 = add x.1 0
x.1 = mul 1 x.1
y.2 = 5
y.2 = y.2
print x.1
print y.2
)";
    constexpr auto kExpected = R"(y.2 = 5
y.2 = 5
print x.1
print 5
)";
    EXPECT_EQ(RunAndCheckConstFold(kInput), kExpected);
}

TEST(ConstFoldTest, HandlesSelfAliasingAndUnknownOverwrites) {
    constexpr auto kInput    = R"(x.1 = 7
x.1 = add x.1 1
print x.1
x.1 = add x.1 y.2
print x.1
x.1 = 3
x.1 = y.2
print x.1
)";
    constexpr auto kExpected = R"(x.1 = 7
x.1 = 8
print 8
x.1 = add 8 y.2
print x.1
x.1 = 3
x.1 = y.2
print x.1
)";
    EXPECT_EQ(RunAndCheckConstFold(kInput), kExpected);
}

TEST(ConstFoldTest, ClearsConstantTableAtLabelsForLoopSafety) {
    constexpr auto kInput = R"(x.1 = 7
L0:
t0 = add x.1 1
print t0
ifFalse t0 goto L1
x.1 = 2
L1:
print x.1
)";
    EXPECT_EQ(RunAndCheckConstFold(kInput), kInput);
}

TEST(ConstFoldTest, FoldsConstantConditionalBranches) {
    constexpr auto kInput    = R"(ifFalse 0 goto L0
ifFalse -2147483648 goto L1
c.1 = 1
ifTrue c.1 goto L2
d.2 = 0
ifTrue d.2 goto L3
L0:
L1:
L2:
L3:
)";
    constexpr auto kExpected = R"(goto L0
c.1 = 1
goto L2
d.2 = 0
L0:
L1:
L2:
L3:
)";
    EXPECT_EQ(RunAndCheckConstFold(kInput), kExpected);
}

TEST(ConstFoldTest, DistinguishesCollidingVariableTokensAndTemps) {
    constexpr auto kInput    = R"(a.0 = 10
a0.0 = 20
t0 = 30
t1 = add a.0 a0.0
t2 = add t1 t0
print t2
)";
    constexpr auto kExpected = R"(a.0 = 10
a0.0 = 20
t0 = 30
t1 = 30
t2 = 60
print 60
)";
    EXPECT_EQ(RunAndCheckConstFold(kInput), kExpected);
}

TEST(ConstFoldTest, RespectsBisectLimitMidPassAndPreservesSemantics) {
    constexpr auto kInput = R"(x.1 = 10
y.2 = 20
t0 = add x.1 y.2
t1 = mul t0 2
ifFalse t1 goto L0
print t1
goto L1
L0:
print 0
L1:
)";
    ir::Program    full   = opt::test::ParseTac(kInput);
    const auto     stats  = Optimize(full, PassAOnly());
    ASSERT_GT(stats.rewrites_applied, 1U);
    EXPECT_FALSE(stats.hit_bisect_limit);

    for (std::size_t limit = 0; limit <= stats.rewrites_applied + 1; ++limit) {
        ir::Program partial       = opt::test::ParseTac(kInput);
        const auto  partial_stats = Optimize(partial, PassAOnly(limit));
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
        EXPECT_EQ(out.str(), "60\n");
    }
}

}  // namespace
}  // namespace opt
