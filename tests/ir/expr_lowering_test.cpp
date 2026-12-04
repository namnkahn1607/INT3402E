#include <gtest/gtest.h>

#include <array>
#include <cstdint>

#include "ir/tac.h"
#include "lowering_test_helper.h"

namespace ir {
namespace {

using ir::test::LowerSource;

TEST(ExprLoweringTest, EmptyTranslationUnitProducesEmptyProgram) {
    const Program program = LowerSource("");
    EXPECT_TRUE(program.instructions.empty());
}

TEST(ExprLoweringTest, IntLiteralsEmitDirectlyWithoutTemporaries) {
    struct Case {
        const char*  source;
        std::int32_t value;
    };
    for (const auto& test_case : std::to_array<Case>({
             {.source = "print(0);", .value = 0},
             {.source = "print(42);", .value = 42},
             {.source = "print(2147483647);", .value = 2147483647},
         })) {
        SCOPED_TRACE(test_case.source);
        const Program expected{{PrintInst{Int{test_case.value}}}};
        EXPECT_EQ(LowerSource(test_case.source), expected);
    }
}

TEST(ExprLoweringTest, BoolLiteralsEraseToZeroAndOne) {
    struct Case {
        const char*  source;
        std::int32_t value;
    };
    for (const auto& test_case : std::to_array<Case>({
             {.source = "print(false);", .value = 0},
             {.source = "print(true);", .value = 1},
         })) {
        SCOPED_TRACE(test_case.source);
        const Program expected{{PrintInst{Int{test_case.value}}}};
        EXPECT_EQ(LowerSource(test_case.source), expected);
    }
}

TEST(ExprLoweringTest, SupportedBinaryOperatorsLowerToExpectedOpcodes) {
    struct Case {
        const char* source;
        BinOp       op;
        Operand     lhs;
        Operand     rhs;
    };
    for (const auto& test_case : std::to_array<Case>({
             {.source = "print(2 + 3);", .op = BinOp::Add, .lhs = Int{2}, .rhs = Int{3}},
             {.source = "print(2 * 3);", .op = BinOp::Mul, .lhs = Int{2}, .rhs = Int{3}},
             {.source = "print(5 > 2);", .op = BinOp::Gt, .lhs = Int{5}, .rhs = Int{2}},
             {.source = "print(5 >= 5);", .op = BinOp::Ge, .lhs = Int{5}, .rhs = Int{5}},
             {.source = "print(5 == 5);", .op = BinOp::Eq, .lhs = Int{5}, .rhs = Int{5}},
             {.source = "print(true == false);", .op = BinOp::Eq, .lhs = Int{1}, .rhs = Int{0}},
         })) {
        SCOPED_TRACE(test_case.source);
        const Program expected{{
            BinOpInst{
                .dst = Temp{0}, .op = test_case.op, .lhs = test_case.lhs, .rhs = test_case.rhs},
            PrintInst{Temp{0}},
        }};
        EXPECT_EQ(LowerSource(test_case.source), expected);
    }
}

TEST(ExprLoweringTest, PrecedenceAndNestedExpressionsAllocateTempsLeftToRight) {
    {
        const Program expected{{
            BinOpInst{.dst = Temp{0}, .op = BinOp::Mul, .lhs = Int{2}, .rhs = Int{3}},
            BinOpInst{.dst = Temp{1}, .op = BinOp::Add, .lhs = Int{1}, .rhs = Temp{0}},
            PrintInst{Temp{1}},
        }};
        EXPECT_EQ(LowerSource("print(1 + 2 * 3);"), expected);
    }
    {
        const Program expected{{
            BinOpInst{.dst = Temp{0}, .op = BinOp::Add, .lhs = Int{1}, .rhs = Int{2}},
            BinOpInst{.dst = Temp{1}, .op = BinOp::Mul, .lhs = Temp{0}, .rhs = Int{3}},
            PrintInst{Temp{1}},
        }};
        EXPECT_EQ(LowerSource("print((1 + 2) * 3);"), expected);
    }
    {
        const Program expected{{
            BinOpInst{.dst = Temp{0}, .op = BinOp::Add, .lhs = Int{1}, .rhs = Int{2}},
            BinOpInst{.dst = Temp{1}, .op = BinOp::Add, .lhs = Temp{0}, .rhs = Int{3}},
            PrintInst{Temp{1}},
        }};
        EXPECT_EQ(LowerSource("print(1 + 2 + 3);"), expected);
    }
    {
        const Program expected{{
            BinOpInst{.dst = Temp{0}, .op = BinOp::Add, .lhs = Int{1}, .rhs = Int{2}},
            BinOpInst{.dst = Temp{1}, .op = BinOp::Add, .lhs = Int{3}, .rhs = Int{4}},
            BinOpInst{.dst = Temp{2}, .op = BinOp::Mul, .lhs = Temp{0}, .rhs = Temp{1}},
            PrintInst{Temp{2}},
        }};
        EXPECT_EQ(LowerSource("print((1 + 2) * (3 + 4));"), expected);
    }
    {
        const Program expected{{
            BinOpInst{.dst = Temp{0}, .op = BinOp::Add, .lhs = Int{1}, .rhs = Int{2}},
            BinOpInst{.dst = Temp{1}, .op = BinOp::Ge, .lhs = Temp{0}, .rhs = Int{3}},
            BinOpInst{.dst = Temp{2}, .op = BinOp::Eq, .lhs = Temp{1}, .rhs = Int{1}},
            PrintInst{Temp{2}},
        }};
        EXPECT_EQ(LowerSource("print(1 + 2 >= 3 == true);"), expected);
    }
}

TEST(ExprLoweringTest, TempCounterIsMonotonicAcrossStatements) {
    const Program expected{{
        BinOpInst{.dst = Temp{0}, .op = BinOp::Add, .lhs = Int{1}, .rhs = Int{2}},
        PrintInst{Temp{0}},
        BinOpInst{.dst = Temp{1}, .op = BinOp::Mul, .lhs = Int{3}, .rhs = Int{4}},
        PrintInst{Temp{1}},
    }};
    EXPECT_EQ(LowerSource("print(1 + 2); print(3 * 4);"), expected);
}

}  // namespace
}  // namespace ir
