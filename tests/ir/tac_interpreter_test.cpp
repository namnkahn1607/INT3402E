#include "ir/tac_interpreter.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <ios>
#include <limits>
#include <sstream>
#include <string>

#include "ir/tac.h"

namespace ir {
namespace {

TEST(TacInterpreterTest, EmptyProgramSucceedsEvenWithZeroStepLimit) {
    const Program empty;

    std::ostringstream default_out;
    const auto         default_res = InterpretTac(empty, default_out);
    EXPECT_EQ(default_res.status, InterpretStatus::Ok);
    EXPECT_EQ(default_res.steps_executed, 0U);
    EXPECT_EQ(default_res.pc, 0U);
    EXPECT_TRUE(default_res.message.empty());
    EXPECT_EQ(default_out.str(), "");

    std::ostringstream zero_out;
    const auto         zero_res = InterpretTac(empty, zero_out, {.step_limit = 0});
    EXPECT_EQ(zero_res.status, InterpretStatus::Ok);
    EXPECT_EQ(zero_res.steps_executed, 0U);
    EXPECT_EQ(zero_res.pc, 0U);
    EXPECT_TRUE(zero_res.message.empty());
    EXPECT_EQ(zero_out.str(), "");
}

TEST(TacInterpreterTest, ExecutesCopiesAndAllBinaryOperations) {
    const Var     x{.name = "x", .id = 1};
    const Var     y{.name = "y", .id = 2};
    const Program program{{
        LabelInst{Label{0}},
        CopyInst{.dst = x, .src = Int{3}},
        CopyInst{.dst = Temp{0}, .src = x},
        CopyInst{.dst = y, .src = Temp{0}},
        BinOpInst{.dst = Temp{1}, .op = BinOp::Add, .lhs = y, .rhs = Int{4}},
        BinOpInst{.dst = Temp{2}, .op = BinOp::Mul, .lhs = Temp{1}, .rhs = Int{2}},
        BinOpInst{.dst = Temp{3}, .op = BinOp::Eq, .lhs = Temp{2}, .rhs = Int{14}},
        BinOpInst{.dst = Temp{4}, .op = BinOp::Eq, .lhs = Temp{2}, .rhs = Int{15}},
        BinOpInst{.dst = Temp{5}, .op = BinOp::Gt, .lhs = Temp{2}, .rhs = Int{13}},
        BinOpInst{.dst = Temp{6}, .op = BinOp::Gt, .lhs = Temp{2}, .rhs = Int{14}},
        BinOpInst{.dst = Temp{7}, .op = BinOp::Ge, .lhs = Temp{2}, .rhs = Int{14}},
        BinOpInst{.dst = Temp{8}, .op = BinOp::Ge, .lhs = Temp{2}, .rhs = Int{15}},
        PrintInst{y},
        PrintInst{Temp{1}},
        PrintInst{Temp{2}},
        PrintInst{Temp{3}},
        PrintInst{Temp{4}},
        PrintInst{Temp{5}},
        PrintInst{Temp{6}},
        PrintInst{Temp{7}},
        PrintInst{Temp{8}},
        PrintInst{Int{99}},
    }};

    std::ostringstream out;
    const auto         res = InterpretTac(program, out);
    EXPECT_EQ(res.status, InterpretStatus::Ok);
    EXPECT_EQ(res.steps_executed, program.instructions.size());
    EXPECT_EQ(res.pc, program.instructions.size());
    EXPECT_TRUE(res.message.empty());
    EXPECT_EQ(out.str(), "3\n7\n14\n1\n0\n1\n0\n1\n0\n99\n");
}

TEST(TacInterpreterTest, WrapsAddAndMulInThirtyTwoBitsWithoutUb) {
    constexpr auto kMinInt = std::numeric_limits<std::int32_t>::min();
    constexpr auto kMaxInt = std::numeric_limits<std::int32_t>::max();

    const Program program{{
        BinOpInst{.dst = Temp{0}, .op = BinOp::Add, .lhs = Int{kMaxInt}, .rhs = Int{1}},
        BinOpInst{.dst = Temp{1}, .op = BinOp::Add, .lhs = Int{kMinInt}, .rhs = Int{kMinInt}},
        BinOpInst{.dst = Temp{2}, .op = BinOp::Add, .lhs = Int{kMinInt}, .rhs = Int{-1}},
        BinOpInst{.dst = Temp{3}, .op = BinOp::Mul, .lhs = Int{1073741824}, .rhs = Int{2}},
        BinOpInst{.dst = Temp{4}, .op = BinOp::Mul, .lhs = Int{kMinInt}, .rhs = Int{-1}},
        BinOpInst{.dst = Temp{5}, .op = BinOp::Mul, .lhs = Int{65536}, .rhs = Int{65536}},
        BinOpInst{.dst = Temp{6}, .op = BinOp::Mul, .lhs = Int{-1}, .rhs = Int{-1}},
        PrintInst{Temp{0}},
        PrintInst{Temp{1}},
        PrintInst{Temp{2}},
        PrintInst{Temp{3}},
        PrintInst{Temp{4}},
        PrintInst{Temp{5}},
        PrintInst{Temp{6}},
    }};

    std::ostringstream out;
    const auto         res = InterpretTac(program, out);
    EXPECT_EQ(res.status, InterpretStatus::Ok);
    EXPECT_EQ(out.str(),
              "-2147483648\n"
              "0\n"
              "2147483647\n"
              "-2147483648\n"
              "-2147483648\n"
              "0\n"
              "1\n");
}

TEST(TacInterpreterTest, EvaluatesSignedComparisonBoundaries) {
    constexpr auto kMinInt = std::numeric_limits<std::int32_t>::min();
    constexpr auto kMaxInt = std::numeric_limits<std::int32_t>::max();

    const Program program{{
        BinOpInst{.dst = Temp{0}, .op = BinOp::Gt, .lhs = Int{kMaxInt}, .rhs = Int{kMinInt}},
        BinOpInst{.dst = Temp{1}, .op = BinOp::Gt, .lhs = Int{kMinInt}, .rhs = Int{kMaxInt}},
        BinOpInst{.dst = Temp{2}, .op = BinOp::Ge, .lhs = Int{kMinInt}, .rhs = Int{kMinInt}},
        BinOpInst{.dst = Temp{3}, .op = BinOp::Ge, .lhs = Int{kMaxInt}, .rhs = Int{kMinInt}},
        BinOpInst{.dst = Temp{4}, .op = BinOp::Ge, .lhs = Int{kMinInt}, .rhs = Int{kMaxInt}},
        BinOpInst{.dst = Temp{5}, .op = BinOp::Eq, .lhs = Int{kMinInt}, .rhs = Int{kMinInt}},
        BinOpInst{.dst = Temp{6}, .op = BinOp::Eq, .lhs = Int{kMinInt}, .rhs = Int{kMaxInt}},
        PrintInst{Temp{0}},
        PrintInst{Temp{1}},
        PrintInst{Temp{2}},
        PrintInst{Temp{3}},
        PrintInst{Temp{4}},
        PrintInst{Temp{5}},
        PrintInst{Temp{6}},
    }};

    std::ostringstream out;
    const auto         res = InterpretTac(program, out);
    EXPECT_EQ(res.status, InterpretStatus::Ok);
    EXPECT_EQ(out.str(), "1\n0\n1\n1\n0\n1\n0\n");
}

TEST(TacInterpreterTest, PrintsBoundaryIntegersAndIgnoresStreamFlags) {
    constexpr auto kMinInt = std::numeric_limits<std::int32_t>::min();
    constexpr auto kMaxInt = std::numeric_limits<std::int32_t>::max();

    const Program program{{
        PrintInst{Int{0}},
        PrintInst{Int{1}},
        PrintInst{Int{-1}},
        PrintInst{Int{10001}},
        PrintInst{Int{-10001}},
        PrintInst{Int{kMaxInt}},
        PrintInst{Int{kMinInt}},
    }};

    std::ostringstream out;
    out << std::hex << std::showbase << std::showpos << std::uppercase;
    const auto res = InterpretTac(program, out);
    EXPECT_EQ(res.status, InterpretStatus::Ok);
    EXPECT_EQ(out.str(), "0\n1\n-1\n10001\n-10001\n2147483647\n-2147483648\n");
}

TEST(TacInterpreterTest, ReportsOutputErrorWhenStreamFails) {
    const Program program{{PrintInst{Int{42}}}};

    std::ostringstream out;
    out.setstate(std::ios::badbit);
    const auto res = InterpretTac(program, out);
    EXPECT_EQ(res.status, InterpretStatus::OutputError);
    EXPECT_EQ(res.steps_executed, 0U);
    EXPECT_EQ(res.pc, 0U);
    EXPECT_FALSE(res.message.empty());
}

TEST(TacInterpreterTest, KeepsVariableAndTempNamespacesDistinct) {
    const Var     var_a0{.name = "a", .id = 0};
    const Var     var_a0_0{.name = "a0", .id = 0};
    const Var     var_x1{.name = "x", .id = 1};
    const Var     var_x2{.name = "x", .id = 2};
    const Var     var_t0_1{.name = "t0", .id = 1};
    const Program program{{
        CopyInst{.dst = var_a0, .src = Int{11}},
        CopyInst{.dst = var_a0_0, .src = Int{22}},
        CopyInst{.dst = var_x1, .src = Int{33}},
        CopyInst{.dst = var_x2, .src = Int{44}},
        CopyInst{.dst = var_t0_1, .src = Int{55}},
        CopyInst{.dst = Temp{0}, .src = Int{66}},
        PrintInst{var_a0},
        PrintInst{var_a0_0},
        PrintInst{var_x1},
        PrintInst{var_x2},
        PrintInst{var_t0_1},
        PrintInst{Temp{0}},
    }};

    std::ostringstream out;
    const auto         res = InterpretTac(program, out);
    EXPECT_EQ(res.status, InterpretStatus::Ok);
    EXPECT_EQ(out.str(), "11\n22\n33\n44\n55\n66\n");
}

TEST(TacInterpreterTest, AllowsSelfAliasingAfterInitializationAndTrapsBefore) {
    const Var     x{.name = "x", .id = 1};
    const Program initialized{{
        CopyInst{.dst = x, .src = Int{5}},
        BinOpInst{.dst = x, .op = BinOp::Add, .lhs = x, .rhs = Int{1}},
        BinOpInst{.dst = x, .op = BinOp::Add, .lhs = x, .rhs = x},
        PrintInst{x},
    }};

    std::ostringstream out;
    const auto         ok_res = InterpretTac(initialized, out);
    EXPECT_EQ(ok_res.status, InterpretStatus::Ok);
    EXPECT_EQ(out.str(), "12\n");

    const Program      unwritten_self_copy{{CopyInst{.dst = x, .src = x}}};
    std::ostringstream copy_out;
    const auto         copy_res = InterpretTac(unwritten_self_copy, copy_out);
    EXPECT_EQ(copy_res.status, InterpretStatus::UninitializedRead);
    EXPECT_EQ(copy_res.steps_executed, 0U);
    EXPECT_EQ(copy_res.pc, 0U);
    EXPECT_NE(copy_res.message.find("x.1"), std::string::npos);

    const Program      unwritten_self_binop{{
        BinOpInst{.dst = Temp{0}, .op = BinOp::Add, .lhs = Temp{0}, .rhs = Int{1}},
    }};
    std::ostringstream binop_out;
    const auto         binop_res = InterpretTac(unwritten_self_binop, binop_out);
    EXPECT_EQ(binop_res.status, InterpretStatus::UninitializedRead);
    EXPECT_EQ(binop_res.steps_executed, 0U);
    EXPECT_EQ(binop_res.pc, 0U);
    EXPECT_NE(binop_res.message.find("t0"), std::string::npos);
}

TEST(TacInterpreterTest, TrapsOnUninitializedVarAndTempReadsAcrossInstructions) {
    const Var x{.name = "x", .id = 1};
    const Var y{.name = "y", .id = 2};

    {
        const Program      program{{
            CopyInst{.dst = x, .src = Int{1}},
            CopyInst{.dst = x, .src = y},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(program, out);
        EXPECT_EQ(res.status, InterpretStatus::UninitializedRead);
        EXPECT_EQ(res.steps_executed, 1U);
        EXPECT_EQ(res.pc, 1U);
        EXPECT_NE(res.message.find("y.2"), std::string::npos);
    }

    {
        const Program      program{{
            CopyInst{.dst = x, .src = Temp{3}},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(program, out);
        EXPECT_EQ(res.status, InterpretStatus::UninitializedRead);
        EXPECT_EQ(res.steps_executed, 0U);
        EXPECT_EQ(res.pc, 0U);
        EXPECT_NE(res.message.find("t3"), std::string::npos);
    }

    {
        const Program      program{{
            BinOpInst{.dst = Temp{0}, .op = BinOp::Add, .lhs = x, .rhs = Int{1}},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(program, out);
        EXPECT_EQ(res.status, InterpretStatus::UninitializedRead);
        EXPECT_EQ(res.steps_executed, 0U);
        EXPECT_EQ(res.pc, 0U);
        EXPECT_NE(res.message.find("x.1"), std::string::npos);
    }

    {
        const Program      program{{
            CopyInst{.dst = x, .src = Int{1}},
            BinOpInst{.dst = Temp{0}, .op = BinOp::Mul, .lhs = x, .rhs = Temp{4}},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(program, out);
        EXPECT_EQ(res.status, InterpretStatus::UninitializedRead);
        EXPECT_EQ(res.steps_executed, 1U);
        EXPECT_EQ(res.pc, 1U);
        EXPECT_NE(res.message.find("t4"), std::string::npos);
    }

    {
        const Program      program{{
            PrintInst{y},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(program, out);
        EXPECT_EQ(res.status, InterpretStatus::UninitializedRead);
        EXPECT_EQ(res.steps_executed, 0U);
        EXPECT_EQ(res.pc, 0U);
        EXPECT_NE(res.message.find("y.2"), std::string::npos);
    }

    {
        const Program      program{{
            PrintInst{Temp{5}},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(program, out);
        EXPECT_EQ(res.status, InterpretStatus::UninitializedRead);
        EXPECT_EQ(res.steps_executed, 0U);
        EXPECT_EQ(res.pc, 0U);
        EXPECT_NE(res.message.find("t5"), std::string::npos);
    }
}

TEST(TacInterpreterTest, EnforcesExactStepLimitOnStraightLineProgram) {
    const Var     x{.name = "x", .id = 1};
    const Program program{{
        LabelInst{Label{0}},
        CopyInst{.dst = x, .src = Int{7}},
        PrintInst{x},
    }};

    std::ostringstream exact_out;
    const auto         exact_res = InterpretTac(program, exact_out, {.step_limit = 3});
    EXPECT_EQ(exact_res.status, InterpretStatus::Ok);
    EXPECT_EQ(exact_res.steps_executed, 3U);
    EXPECT_EQ(exact_res.pc, 3U);
    EXPECT_EQ(exact_out.str(), "7\n");

    std::ostringstream short_out;
    const auto         short_res = InterpretTac(program, short_out, {.step_limit = 2});
    EXPECT_EQ(short_res.status, InterpretStatus::StepLimitExceeded);
    EXPECT_EQ(short_res.steps_executed, 2U);
    EXPECT_EQ(short_res.pc, 2U);
    EXPECT_FALSE(short_res.message.empty());
    EXPECT_EQ(short_out.str(), "");
}

}  // namespace
}  // namespace ir
