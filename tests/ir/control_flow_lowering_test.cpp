#include <gtest/gtest.h>

#include "ir/tac.h"
#include "lowering_test_helper.h"

namespace ir {
namespace {

using ir::test::LowerSource;

TEST(ControlFlowLoweringTest, IfWithoutElseLowersToIfFalseAndEndLabel) {
    {
        const Program expected{{
            CondGotoInst{.cond = BranchCond::IfFalse, .value = Int{1}, .target = Label{0}},
            PrintInst{Int{1}},
            LabelInst{Label{0}},
        }};
        EXPECT_EQ(LowerSource("if (true) { print(1); }"), expected);
    }
    {
        const Var     x{.name = "x", .id = 1};
        const Program expected{{
            CopyInst{.dst = x, .src = Int{5}},
            BinOpInst{.dst = Temp{0}, .op = BinOp::Gt, .lhs = x, .rhs = Int{3}},
            CondGotoInst{.cond = BranchCond::IfFalse, .value = Temp{0}, .target = Label{0}},
            PrintInst{x},
            LabelInst{Label{0}},
        }};
        EXPECT_EQ(LowerSource("int x = 5; if (x > 3) { print(x); }"), expected);
    }
}

TEST(ControlFlowLoweringTest, IfWithElseLowersToElseAndEndLabels) {
    const Var     flag{.name = "flag", .id = 1};
    const Var     x{.name = "x", .id = 2};
    const Program expected{{
        CopyInst{.dst = flag, .src = Int{1}},
        CondGotoInst{.cond = BranchCond::IfFalse, .value = flag, .target = Label{0}},
        CopyInst{.dst = x, .src = Int{10}},
        PrintInst{x},
        GotoInst{Label{1}},
        LabelInst{Label{0}},
        PrintInst{Int{0}},
        LabelInst{Label{1}},
    }};
    EXPECT_EQ(LowerSource(R"(
        bool flag = true;
        if (flag) {
            int x = 10;
            print(x);
        } else {
            print(0);
        }
    )"),
              expected);
}

TEST(ControlFlowLoweringTest, EmptyIfAndIfElseBlocksEmitAdjacentLabels) {
    {
        const Program expected{{
            CondGotoInst{.cond = BranchCond::IfFalse, .value = Int{0}, .target = Label{0}},
            LabelInst{Label{0}},
        }};
        EXPECT_EQ(LowerSource("if (false) {}"), expected);
    }
    {
        const Program expected{{
            CondGotoInst{.cond = BranchCond::IfFalse, .value = Int{1}, .target = Label{0}},
            GotoInst{Label{1}},
            LabelInst{Label{0}},
            LabelInst{Label{1}},
        }};
        EXPECT_EQ(LowerSource("if (true) {} else {}"), expected);
    }
}

TEST(ControlFlowLoweringTest, DoWhileLowersToBodyLabelAndIfTrueBackEdge) {
    {
        const Var     x{.name = "x", .id = 1};
        const Program expected{{
            CopyInst{.dst = x, .src = Int{0}},
            LabelInst{Label{0}},
            BinOpInst{.dst = Temp{0}, .op = BinOp::Add, .lhs = x, .rhs = Int{1}},
            CopyInst{.dst = x, .src = Temp{0}},
            BinOpInst{.dst = Temp{1}, .op = BinOp::Gt, .lhs = Int{3}, .rhs = x},
            CondGotoInst{.cond = BranchCond::IfTrue, .value = Temp{1}, .target = Label{0}},
        }};
        EXPECT_EQ(LowerSource("int x = 0; do { x = x + 1; } while (3 > x);"), expected);
    }
    {
        const Program expected{{
            LabelInst{Label{0}},
            CondGotoInst{.cond = BranchCond::IfTrue, .value = Int{0}, .target = Label{0}},
        }};
        EXPECT_EQ(LowerSource("do {} while (false);"), expected);
    }
}

TEST(ControlFlowLoweringTest, ForWithDeclInitAndAssignInitLowerToCanonicalLoop) {
    {
        const Var     i{.name = "i", .id = 1};
        const Program expected{{
            CopyInst{.dst = i, .src = Int{0}},
            LabelInst{Label{0}},
            BinOpInst{.dst = Temp{0}, .op = BinOp::Gt, .lhs = Int{2}, .rhs = i},
            CondGotoInst{.cond = BranchCond::IfFalse, .value = Temp{0}, .target = Label{1}},
            PrintInst{i},
            BinOpInst{.dst = Temp{1}, .op = BinOp::Add, .lhs = i, .rhs = Int{1}},
            CopyInst{.dst = i, .src = Temp{1}},
            GotoInst{Label{0}},
            LabelInst{Label{1}},
        }};
        EXPECT_EQ(LowerSource("for (int i = 0; 2 > i; i = i + 1) { print(i); }"), expected);
    }
    {
        const Var     i{.name = "i", .id = 1};
        const Program expected{{
            CopyInst{.dst = i, .src = Int{0}},
            CopyInst{.dst = i, .src = Int{0}},
            LabelInst{Label{0}},
            BinOpInst{.dst = Temp{0}, .op = BinOp::Gt, .lhs = Int{2}, .rhs = i},
            CondGotoInst{.cond = BranchCond::IfFalse, .value = Temp{0}, .target = Label{1}},
            BinOpInst{.dst = Temp{1}, .op = BinOp::Add, .lhs = i, .rhs = Int{1}},
            CopyInst{.dst = i, .src = Temp{1}},
            GotoInst{Label{0}},
            LabelInst{Label{1}},
        }};
        EXPECT_EQ(LowerSource("int i; for (i = 0; 2 > i; i = i + 1) {}"), expected);
    }
}

TEST(ControlFlowLoweringTest, NestedControlFlowAllocatesOuterLabelsFirstAndReinitializesLoopDecls) {
    {
        const Var     i{.name = "i", .id = 1};
        const Var     x{.name = "x", .id = 2};
        const Program expected{{
            CopyInst{.dst = i, .src = Int{0}},
            LabelInst{Label{0}},
            BinOpInst{.dst = Temp{0}, .op = BinOp::Gt, .lhs = Int{2}, .rhs = i},
            CondGotoInst{.cond = BranchCond::IfFalse, .value = Temp{0}, .target = Label{1}},
            CopyInst{.dst = x, .src = Int{0}},
            LabelInst{Label{2}},
            BinOpInst{.dst = Temp{1}, .op = BinOp::Add, .lhs = x, .rhs = Int{1}},
            CopyInst{.dst = x, .src = Temp{1}},
            BinOpInst{.dst = Temp{2}, .op = BinOp::Gt, .lhs = Int{3}, .rhs = x},
            CondGotoInst{.cond = BranchCond::IfTrue, .value = Temp{2}, .target = Label{2}},
            BinOpInst{.dst = Temp{3}, .op = BinOp::Add, .lhs = i, .rhs = Int{1}},
            CopyInst{.dst = i, .src = Temp{3}},
            GotoInst{Label{0}},
            LabelInst{Label{1}},
        }};
        EXPECT_EQ(LowerSource(R"(
            for (int i = 0; 2 > i; i = i + 1) {
                int x;
                do {
                    x = x + 1;
                } while (3 > x);
            }
        )"),
                  expected);
    }
    {
        const Var     outer_i{.name = "i", .id = 1};
        const Var     inner_i{.name = "i", .id = 2};
        const Program expected{{
            CopyInst{.dst = outer_i, .src = Int{0}},
            LabelInst{Label{0}},
            BinOpInst{.dst = Temp{0}, .op = BinOp::Gt, .lhs = Int{2}, .rhs = outer_i},
            CondGotoInst{.cond = BranchCond::IfFalse, .value = Temp{0}, .target = Label{1}},
            CopyInst{.dst = inner_i, .src = Int{99}},
            PrintInst{inner_i},
            PrintInst{outer_i},
            BinOpInst{.dst = Temp{1}, .op = BinOp::Add, .lhs = outer_i, .rhs = Int{1}},
            CopyInst{.dst = outer_i, .src = Temp{1}},
            GotoInst{Label{0}},
            LabelInst{Label{1}},
        }};
        EXPECT_EQ(LowerSource(R"(
            for (int i = 0; 2 > i; i = i + 1) {
                {
                    int i = 99;
                    print(i);
                }
                print(i);
            }
        )"),
                  expected);
    }
}

}  // namespace
}  // namespace ir
