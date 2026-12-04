#include <gtest/gtest.h>

#include "ir/tac.h"
#include "lowering_test_helper.h"

namespace ir {
namespace {

using ir::test::LowerSource;

TEST(StmtLoweringTest, UninitializedDeclarationsEmitZeroInitWithMonotonicIds) {
    const Program expected{{
        CopyInst{.dst = Var{.name = "x", .id = 1}, .src = Int{0}},
        CopyInst{.dst = Var{.name = "flag", .id = 2}, .src = Int{0}},
    }};
    EXPECT_EQ(LowerSource("int x; bool flag;"), expected);
}

TEST(StmtLoweringTest, InitializedDeclarationsLowerLiteralsVarsAndBinaryExprs) {
    const Var     x{.name = "x", .id = 1};
    const Var     flag{.name = "flag", .id = 2};
    const Var     y{.name = "y", .id = 3};
    const Program expected{{
        BinOpInst{.dst = Temp{0}, .op = BinOp::Mul, .lhs = Int{2}, .rhs = Int{3}},
        BinOpInst{.dst = Temp{1}, .op = BinOp::Add, .lhs = Int{1}, .rhs = Temp{0}},
        CopyInst{.dst = x, .src = Temp{1}},
        BinOpInst{.dst = Temp{2}, .op = BinOp::Ge, .lhs = x, .rhs = Int{7}},
        BinOpInst{.dst = Temp{3}, .op = BinOp::Eq, .lhs = Temp{2}, .rhs = Int{1}},
        CopyInst{.dst = flag, .src = Temp{3}},
        CopyInst{.dst = y, .src = x},
    }};
    EXPECT_EQ(LowerSource("int x = 1 + 2 * 3; bool flag = x >= 7 == true; int y = x;"), expected);
}

TEST(StmtLoweringTest, EmptyAndNestedCompoundBlocksEmitNoExtraInstructions) {
    const Var     x{.name = "x", .id = 1};
    const Program expected{{
        CopyInst{.dst = x, .src = Int{1}},
        PrintInst{x},
    }};
    EXPECT_EQ(LowerSource("{ {} } int x = 1; { print(x); }"), expected);
}

TEST(StmtLoweringTest, ShadowingAssignsDistinctIdsAndRestoresOuterBinding) {
    const Var     x1{.name = "x", .id = 1};
    const Var     x2{.name = "x", .id = 2};
    const Var     x3{.name = "x", .id = 3};
    const Program expected{{
        CopyInst{.dst = x1, .src = Int{1}},
        CopyInst{.dst = x2, .src = Int{2}},
        CopyInst{.dst = x3, .src = Int{1}},
        PrintInst{x3},
        PrintInst{x2},
        PrintInst{x1},
    }};
    EXPECT_EQ(LowerSource(R"(
        int x = 1;
        {
            int x = 2;
            {
                bool x = true;
                print(x);
            }
            print(x);
        }
        print(x);
    )"),
              expected);
}

TEST(StmtLoweringTest, AssignmentsUpdateExistingSlotIncludingSelfAliasing) {
    const Var     x{.name = "x", .id = 1};
    const Program expected{{
        CopyInst{.dst = x, .src = Int{1}},
        CopyInst{.dst = x, .src = Int{2}},
        CopyInst{.dst = x, .src = x},
        BinOpInst{.dst = Temp{0}, .op = BinOp::Add, .lhs = x, .rhs = Int{1}},
        CopyInst{.dst = x, .src = Temp{0}},
        PrintInst{x},
    }};
    EXPECT_EQ(LowerSource("int x = 1; x = 2; x = x; x = x + 1; print(x);"), expected);
}

TEST(StmtLoweringTest, BlockAssignmentMutatesOuterBeforeInnerShadow) {
    const Var     outer_x{.name = "x", .id = 1};
    const Var     inner_x{.name = "x", .id = 2};
    const Program expected{{
        CopyInst{.dst = outer_x, .src = Int{1}},
        CopyInst{.dst = outer_x, .src = Int{10}},
        CopyInst{.dst = inner_x, .src = Int{20}},
        BinOpInst{.dst = Temp{0}, .op = BinOp::Add, .lhs = inner_x, .rhs = Int{1}},
        CopyInst{.dst = inner_x, .src = Temp{0}},
        PrintInst{inner_x},
        PrintInst{outer_x},
    }};
    EXPECT_EQ(LowerSource(R"(
        int x = 1;
        {
            x = 10;
            int x = 20;
            x = x + 1;
            print(x);
        }
        print(x);
    )"),
              expected);
}

TEST(StmtLoweringTest, TacNamespaceCollidingVariableNamesAreAlphaRenamed) {
    const Var     t0_var{.name = "t0", .id = 1};
    const Var     l0_var{.name = "L0", .id = 2};
    const Var     add_var{.name = "add", .id = 3};
    const Program expected{{
        CopyInst{.dst = t0_var, .src = Int{1}},
        CopyInst{.dst = l0_var, .src = Int{2}},
        BinOpInst{.dst = Temp{0}, .op = BinOp::Add, .lhs = t0_var, .rhs = l0_var},
        CopyInst{.dst = add_var, .src = Temp{0}},
        PrintInst{add_var},
    }};
    EXPECT_EQ(LowerSource("int t0 = 1; int L0 = 2; int add = t0 + L0; print(add);"), expected);
}

}  // namespace
}  // namespace ir
