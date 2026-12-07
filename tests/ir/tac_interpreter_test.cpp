#include "ir/tac_interpreter.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <ios>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "common/diagnostic.h"
#include "common/source.h"
#include "ir/tac.h"
#include "ir/tac_eval.h"
#include "ir/tac_reader.h"
#include "lowering_test_helper.h"

namespace ir {
namespace {

struct ExpectedOutcome {
    std::string        stdout_text;
    std::optional<int> exit_code;
};

void SkipJsonWhitespace(std::string_view& input) {
    while (!input.empty() && (input.front() == ' ' || input.front() == '\t' ||
                              input.front() == '\r' || input.front() == '\n')) {
        input.remove_prefix(1);
    }
}

bool ConsumeChar(std::string_view& input, char expected) {
    SkipJsonWhitespace(input);
    if (input.empty() || input.front() != expected) return false;
    input.remove_prefix(1);
    return true;
}

std::optional<std::string> ParseJsonString(std::string_view& input) {
    SkipJsonWhitespace(input);
    if (input.empty() || input.front() != '"') return std::nullopt;
    input.remove_prefix(1);

    std::string result;
    while (!input.empty()) {
        const char ch = input.front();
        input.remove_prefix(1);
        if (ch == '"') return result;
        if (ch != '\\') {
            result.push_back(ch);
            continue;
        }
        if (input.empty()) return std::nullopt;
        const char esc = input.front();
        input.remove_prefix(1);
        switch (esc) {
            case '"': result.push_back('"'); break;
            case '\\': result.push_back('\\'); break;
            case 'n': result.push_back('\n'); break;
            case 'r': result.push_back('\r'); break;
            case 't': result.push_back('\t'); break;
            default: return std::nullopt;
        }
    }
    return std::nullopt;
}

std::optional<std::optional<int>> ParseJsonExitCode(std::string_view& input) {
    SkipJsonWhitespace(input);
    if (input.starts_with("null")) {
        input.remove_prefix(4);
        return std::optional<int>{std::nullopt};
    }
    int value            = 0;
    const auto [ptr, ec] = std::from_chars(input.data(), input.data() + input.size(), value);
    if (ec != std::errc{} || ptr == input.data()) return std::nullopt;
    input.remove_prefix(static_cast<std::size_t>(ptr - input.data()));
    return std::optional<int>{value};
}

std::optional<ExpectedOutcome> ParseExpectedJson(std::string_view input) {
    if (!ConsumeChar(input, '{')) return std::nullopt;

    std::optional<std::string>        stdout_text;
    std::optional<std::optional<int>> exit_code;

    if (!ConsumeChar(input, '}')) {
        for (;;) {
            const auto key = ParseJsonString(input);
            if (!key || !ConsumeChar(input, ':')) return std::nullopt;
            if (*key == "stdout") {
                if (stdout_text.has_value()) return std::nullopt;
                stdout_text = ParseJsonString(input);
                if (!stdout_text) return std::nullopt;
            } else if (*key == "exit_code") {
                if (exit_code.has_value()) return std::nullopt;
                exit_code = ParseJsonExitCode(input);
                if (!exit_code) return std::nullopt;
            } else {
                return std::nullopt;
            }
            if (ConsumeChar(input, '}')) break;
            if (!ConsumeChar(input, ',')) return std::nullopt;
        }
    }

    SkipJsonWhitespace(input);
    if (!input.empty() || !stdout_text.has_value() || !exit_code.has_value()) {
        return std::nullopt;
    }
    return ExpectedOutcome{.stdout_text = std::move(*stdout_text), .exit_code = *exit_code};
}

std::vector<std::filesystem::path> ListFixtures(const auto& entries, std::string_view ext) {
    std::vector<std::filesystem::path> fixtures;
    for (const auto& entry : entries) {
        if (entry.is_regular_file() && entry.path().extension() == ext) {
            fixtures.push_back(entry.path());
        }
    }
    std::ranges::sort(fixtures);
    return fixtures;
}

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

TEST(TacInterpreterTest, ExecutesForwardGotoAndTrailingLabelExit) {
    const Program program{{
        PrintInst{Int{1}},
        GotoInst{Label{0}},
        PrintInst{Int{99}},
        LabelInst{Label{0}},
    }};

    std::ostringstream out;
    const auto         res = InterpretTac(program, out);
    EXPECT_EQ(res.status, InterpretStatus::Ok);
    EXPECT_EQ(res.steps_executed, 3U);
    EXPECT_EQ(res.pc, 4U);
    EXPECT_EQ(out.str(), "1\n");
}

TEST(TacInterpreterTest, ExecutesLoopsWithIfFalseGotoAndIfTrue) {
    const Var     i{.name = "i", .id = 1};
    const Program for_loop{{
        CopyInst{.dst = i, .src = Int{0}},
        LabelInst{Label{0}},
        BinOpInst{.dst = Temp{0}, .op = BinOp::Gt, .lhs = Int{3}, .rhs = i},
        CondGotoInst{.cond = BranchCond::IfFalse, .value = Temp{0}, .target = Label{1}},
        PrintInst{i},
        BinOpInst{.dst = i, .op = BinOp::Add, .lhs = i, .rhs = Int{1}},
        GotoInst{Label{0}},
        LabelInst{Label{1}},
    }};

    std::ostringstream for_out;
    const auto         for_res = InterpretTac(for_loop, for_out);
    EXPECT_EQ(for_res.status, InterpretStatus::Ok);
    EXPECT_EQ(for_out.str(), "0\n1\n2\n");

    const Var     x{.name = "x", .id = 1};
    const Program do_while_loop{{
        CopyInst{.dst = x, .src = Int{0}},
        LabelInst{Label{0}},
        BinOpInst{.dst = x, .op = BinOp::Add, .lhs = x, .rhs = Int{1}},
        PrintInst{x},
        BinOpInst{.dst = Temp{0}, .op = BinOp::Gt, .lhs = Int{3}, .rhs = x},
        CondGotoInst{.cond = BranchCond::IfTrue, .value = Temp{0}, .target = Label{0}},
    }};

    std::ostringstream do_out;
    const auto         do_res = InterpretTac(do_while_loop, do_out);
    EXPECT_EQ(do_res.status, InterpretStatus::Ok);
    EXPECT_EQ(do_out.str(), "1\n2\n3\n");
}

TEST(TacInterpreterTest, EvaluatesConditionalBranchTruthinessAcrossOperandKinds) {
    constexpr auto                    kMinInt = std::numeric_limits<std::int32_t>::min();
    const Var                         v{.name = "v", .id = 1};
    const std::array<std::int32_t, 4> values{0, 1, -1, kMinInt};

    auto run_branch = [](BranchCond cond, const Operand& value, std::optional<Place> init) {
        Program program;
        program.instructions.reserve(7);
        if (init) program.instructions.emplace_back(CopyInst{.dst = *init, .src = value});
        const Operand cond_operand = init ? ToOperand(*init) : value;
        program.instructions.emplace_back(
            CondGotoInst{.cond = cond, .value = cond_operand, .target = Label{0}});
        program.instructions.emplace_back(PrintInst{Int{0}});
        program.instructions.emplace_back(GotoInst{Label{1}});
        program.instructions.emplace_back(LabelInst{Label{0}});
        program.instructions.emplace_back(PrintInst{Int{1}});
        program.instructions.emplace_back(LabelInst{Label{1}});

        std::ostringstream out;
        const auto         res = InterpretTac(program, out);
        EXPECT_EQ(res.status, InterpretStatus::Ok);
        return out.str();
    };

    for (const std::int32_t val : values) {
        const std::string expected_if_false = (val == 0) ? "1\n" : "0\n";
        const std::string expected_if_true  = (val != 0) ? "1\n" : "0\n";

        EXPECT_EQ(run_branch(BranchCond::IfFalse, Int{val}, std::nullopt), expected_if_false);
        EXPECT_EQ(run_branch(BranchCond::IfFalse, Int{val}, v), expected_if_false);
        EXPECT_EQ(run_branch(BranchCond::IfFalse, Int{val}, Temp{0}), expected_if_false);

        EXPECT_EQ(run_branch(BranchCond::IfTrue, Int{val}, std::nullopt), expected_if_true);
        EXPECT_EQ(run_branch(BranchCond::IfTrue, Int{val}, v), expected_if_true);
        EXPECT_EQ(run_branch(BranchCond::IfTrue, Int{val}, Temp{0}), expected_if_true);
    }
}

TEST(TacInterpreterTest, DetectsPathSensitiveUninitializedReadsAndConditionReads) {
    const Var x{.name = "x", .id = 1};

    {
        const Program      skipped_write{{
            CondGotoInst{.cond = BranchCond::IfFalse, .value = Int{0}, .target = Label{0}},
            CopyInst{.dst = x, .src = Int{1}},
            LabelInst{Label{0}},
            PrintInst{x},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(skipped_write, out);
        EXPECT_EQ(res.status, InterpretStatus::UninitializedRead);
        EXPECT_EQ(res.steps_executed, 2U);
        EXPECT_EQ(res.pc, 3U);
        EXPECT_EQ(out.str(), "");
        EXPECT_NE(res.message.find("x.1"), std::string::npos);
    }

    {
        const Program      executed_write{{
            CondGotoInst{.cond = BranchCond::IfFalse, .value = Int{1}, .target = Label{0}},
            CopyInst{.dst = x, .src = Int{1}},
            LabelInst{Label{0}},
            PrintInst{x},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(executed_write, out);
        EXPECT_EQ(res.status, InterpretStatus::Ok);
        EXPECT_EQ(out.str(), "1\n");
    }

    {
        const Program      unwritten_var_cond{{
            CondGotoInst{.cond = BranchCond::IfTrue, .value = x, .target = Label{0}},
            LabelInst{Label{0}},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(unwritten_var_cond, out);
        EXPECT_EQ(res.status, InterpretStatus::UninitializedRead);
        EXPECT_EQ(res.steps_executed, 0U);
        EXPECT_EQ(res.pc, 0U);
        EXPECT_NE(res.message.find("x.1"), std::string::npos);
    }

    {
        const Program      unwritten_temp_cond{{
            CondGotoInst{.cond = BranchCond::IfFalse, .value = Temp{0}, .target = Label{0}},
            LabelInst{Label{0}},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(unwritten_temp_cond, out);
        EXPECT_EQ(res.status, InterpretStatus::UninitializedRead);
        EXPECT_EQ(res.steps_executed, 0U);
        EXPECT_EQ(res.pc, 0U);
        EXPECT_NE(res.message.find("t0"), std::string::npos);
    }
}

TEST(TacInterpreterTest, RejectsDuplicateLabelsBeforeExecution) {
    const Program program{{
        PrintInst{Int{42}},
        LabelInst{Label{0}},
        LabelInst{Label{0}},
    }};

    std::ostringstream out;
    const auto         res = InterpretTac(program, out);
    EXPECT_EQ(res.status, InterpretStatus::DuplicateLabel);
    EXPECT_EQ(res.steps_executed, 0U);
    EXPECT_EQ(res.pc, 2U);
    EXPECT_EQ(out.str(), "");
    EXPECT_NE(res.message.find("L0"), std::string::npos);
}

TEST(TacInterpreterTest, RejectsUndefinedLabelsOnTakenAndUntakenBranchesBeforeExecution) {
    {
        const Program      taken{{
            PrintInst{Int{42}},
            GotoInst{Label{9}},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(taken, out);
        EXPECT_EQ(res.status, InterpretStatus::UndefinedLabel);
        EXPECT_EQ(res.steps_executed, 0U);
        EXPECT_EQ(res.pc, 1U);
        EXPECT_EQ(out.str(), "");
        EXPECT_NE(res.message.find("L9"), std::string::npos);
    }

    {
        const Program      untaken{{
            PrintInst{Int{42}},
            CondGotoInst{.cond = BranchCond::IfFalse, .value = Int{1}, .target = Label{7}},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(untaken, out);
        EXPECT_EQ(res.status, InterpretStatus::UndefinedLabel);
        EXPECT_EQ(res.steps_executed, 0U);
        EXPECT_EQ(res.pc, 1U);
        EXPECT_EQ(out.str(), "");
        EXPECT_NE(res.message.find("L7"), std::string::npos);
    }

    {
        const Program      unreachable{{
            GotoInst{Label{0}},
            GotoInst{Label{5}},
            LabelInst{Label{0}},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(unreachable, out);
        EXPECT_EQ(res.status, InterpretStatus::UndefinedLabel);
        EXPECT_EQ(res.steps_executed, 0U);
        EXPECT_EQ(res.pc, 1U);
        EXPECT_EQ(out.str(), "");
        EXPECT_NE(res.message.find("L5"), std::string::npos);
    }
}

TEST(TacInterpreterTest, EnforcesStepLimitOnLoopsAndPreservesPartialOutput) {
    const Program infinite_loop{{
        PrintInst{Int{42}},
        LabelInst{Label{0}},
        GotoInst{Label{0}},
    }};

    std::ostringstream inf_out;
    const auto         inf_res = InterpretTac(infinite_loop, inf_out, {.step_limit = 5});
    EXPECT_EQ(inf_res.status, InterpretStatus::StepLimitExceeded);
    EXPECT_EQ(inf_res.steps_executed, 5U);
    EXPECT_EQ(inf_res.pc, 1U);
    EXPECT_EQ(inf_out.str(), "42\n");
    EXPECT_FALSE(inf_res.message.empty());

    const Var     x{.name = "x", .id = 1};
    const Program finite_loop{{
        CopyInst{.dst = x, .src = Int{0}},
        LabelInst{Label{0}},
        BinOpInst{.dst = x, .op = BinOp::Add, .lhs = x, .rhs = Int{1}},
        BinOpInst{.dst = Temp{0}, .op = BinOp::Gt, .lhs = Int{2}, .rhs = x},
        CondGotoInst{.cond = BranchCond::IfTrue, .value = Temp{0}, .target = Label{0}},
        PrintInst{x},
    }};

    std::ostringstream full_out;
    const auto         full_res = InterpretTac(finite_loop, full_out);
    ASSERT_EQ(full_res.status, InterpretStatus::Ok);
    ASSERT_GT(full_res.steps_executed, 0U);
    EXPECT_EQ(full_out.str(), "2\n");

    std::ostringstream exact_out;
    const auto         exact_res =
        InterpretTac(finite_loop, exact_out, {.step_limit = full_res.steps_executed});
    EXPECT_EQ(exact_res.status, InterpretStatus::Ok);
    EXPECT_EQ(exact_res.steps_executed, full_res.steps_executed);
    EXPECT_EQ(exact_out.str(), "2\n");

    std::ostringstream short_out;
    const auto         short_res =
        InterpretTac(finite_loop, short_out, {.step_limit = full_res.steps_executed - 1});
    EXPECT_EQ(short_res.status, InterpretStatus::StepLimitExceeded);
    EXPECT_EQ(short_res.steps_executed, full_res.steps_executed - 1);
    EXPECT_FALSE(short_res.message.empty());
}

TEST(TacInterpreterTest, InterpretsLoweredUninitializedDeclsShadowingAndLoops) {
    {
        const Program lowered =
            ir::test::LowerSource("int x;\nbool flag;\nprint(x);\nprint(flag);\n");
        std::ostringstream out;
        const auto         res = InterpretTac(lowered, out);
        EXPECT_EQ(res.status, InterpretStatus::Ok);
        EXPECT_EQ(out.str(), "0\n0\n");
    }

    {
        const Program      lowered = ir::test::LowerSource("print(7);\ndo {} while (true);\n");
        std::ostringstream out;
        const auto         res = InterpretTac(lowered, out, {.step_limit = 100});
        EXPECT_EQ(res.status, InterpretStatus::StepLimitExceeded);
        EXPECT_EQ(out.str(), "7\n");
    }

    {
        constexpr auto     kSource = R"(
int x = 2147483647 + 1;
print(x);
if (x == 0) {
    print(99);
} else {
    int x = 5;
    for (int i = 0; 2 > i; i = i + 1) {
        do {
            x = x + 1;
        } while (7 > x);
        print(x);
    }
    print(x);
}
print(x);
)";
        const Program      lowered = ir::test::LowerSource(kSource);
        std::ostringstream out;
        const auto         res = InterpretTac(lowered, out);
        EXPECT_EQ(res.status, InterpretStatus::Ok);
        EXPECT_EQ(out.str(), "-2147483648\n7\n8\n8\n-2147483648\n");
    }
}

TEST(TacInterpreterTest, MatchesExpectedForAllLoweredCorpusFixtures) {
    const auto fixtures =
        ListFixtures(std::filesystem::recursive_directory_iterator{INT3402E_CORPUS_DIR}, ".cpp");
    ASSERT_FALSE(fixtures.empty());

    for (const auto& path : fixtures) {
        SCOPED_TRACE(path.filename().string());
        common::DiagnosisEngine source_diag;
        const auto              source = common::LoadSource(path.string(), source_diag);
        EXPECT_TRUE(source_diag.Collected().empty());
        ASSERT_TRUE(source.has_value());

        auto expected_path = path;
        expected_path.replace_extension(".expected");
        common::DiagnosisEngine expected_diag;
        const auto expected_raw = common::LoadSource(expected_path.string(), expected_diag);
        EXPECT_TRUE(expected_diag.Collected().empty());
        ASSERT_TRUE(expected_raw.has_value());

        const auto expected = ParseExpectedJson(expected_raw->text);
        ASSERT_TRUE(expected.has_value());
        ASSERT_EQ(expected->exit_code, 0);

        const Program      lowered = ir::test::LowerSource(source->text);
        std::ostringstream out;
        const auto         res = InterpretTac(lowered, out);
        EXPECT_EQ(res.status, InterpretStatus::Ok) << res.message;
        EXPECT_EQ(out.str(), expected->stdout_text);
    }
}

TEST(TacInterpreterTest, MatchesExpectedForAllStandaloneTacFixtures) {
    const auto fixtures =
        ListFixtures(std::filesystem::directory_iterator{INT3402E_TAC_FIXTURE_DIR}, ".tac");
    ASSERT_FALSE(fixtures.empty());

    for (const auto& path : fixtures) {
        SCOPED_TRACE(path.filename().string());
        common::DiagnosisEngine tac_diag;
        const auto              source = common::LoadSource(path.string(), tac_diag);
        EXPECT_TRUE(tac_diag.Collected().empty());
        ASSERT_TRUE(source.has_value());

        auto expected_path = path;
        expected_path.replace_extension(".expected");
        common::DiagnosisEngine expected_diag;
        const auto expected_raw = common::LoadSource(expected_path.string(), expected_diag);
        EXPECT_TRUE(expected_diag.Collected().empty());
        ASSERT_TRUE(expected_raw.has_value());

        const auto expected = ParseExpectedJson(expected_raw->text);
        ASSERT_TRUE(expected.has_value());

        common::DiagnosisEngine read_diag;
        const auto              parsed = ReadTac(source->text, read_diag);
        EXPECT_TRUE(read_diag.Collected().empty());
        ASSERT_TRUE(parsed.has_value());

        std::ostringstream out;
        const auto         res = InterpretTac(*parsed, out);
        if (!expected->exit_code.has_value()) {
            EXPECT_EQ(res.status, InterpretStatus::StepLimitExceeded);
        } else {
            EXPECT_EQ(*expected->exit_code, 0);
            EXPECT_EQ(res.status, InterpretStatus::Ok) << res.message;
        }
        EXPECT_EQ(out.str(), expected->stdout_text);
    }
}

TEST(TacEvalTest, EvaluatesWrappingArithmeticAndSignedComparisons) {
    constexpr auto kMinInt = std::numeric_limits<std::int32_t>::min();
    constexpr auto kMaxInt = std::numeric_limits<std::int32_t>::max();

    EXPECT_EQ(EvalBinOp(BinOp::Add, kMaxInt, 1), kMinInt);
    EXPECT_EQ(EvalBinOp(BinOp::Add, kMinInt, -1), kMaxInt);
    EXPECT_EQ(EvalBinOp(BinOp::Add, kMinInt, kMinInt), 0);

    EXPECT_EQ(EvalBinOp(BinOp::Mul, 65536, 65536), 0);
    EXPECT_EQ(EvalBinOp(BinOp::Mul, 1073741824, 2), kMinInt);
    EXPECT_EQ(EvalBinOp(BinOp::Mul, kMinInt, -1), kMinInt);
    EXPECT_EQ(EvalBinOp(BinOp::Mul, -3, 7), -21);

    EXPECT_EQ(EvalBinOp(BinOp::Eq, kMinInt, kMinInt), 1);
    EXPECT_EQ(EvalBinOp(BinOp::Eq, kMinInt, kMaxInt), 0);

    EXPECT_EQ(EvalBinOp(BinOp::Gt, kMaxInt, kMinInt), 1);
    EXPECT_EQ(EvalBinOp(BinOp::Gt, kMinInt, kMaxInt), 0);
    EXPECT_EQ(EvalBinOp(BinOp::Gt, 5, 5), 0);

    EXPECT_EQ(EvalBinOp(BinOp::Ge, kMaxInt, kMinInt), 1);
    EXPECT_EQ(EvalBinOp(BinOp::Ge, kMinInt, kMaxInt), 0);
    EXPECT_EQ(EvalBinOp(BinOp::Ge, kMinInt, kMinInt), 1);
}

TEST(TacEvalTest, EvaluatesBranchConditions) {
    constexpr auto kMinInt = std::numeric_limits<std::int32_t>::min();
    constexpr auto kMaxInt = std::numeric_limits<std::int32_t>::max();

    EXPECT_TRUE(ShouldBranch(BranchCond::IfFalse, 0));
    EXPECT_FALSE(ShouldBranch(BranchCond::IfFalse, 1));
    EXPECT_FALSE(ShouldBranch(BranchCond::IfFalse, -1));
    EXPECT_FALSE(ShouldBranch(BranchCond::IfFalse, kMinInt));
    EXPECT_FALSE(ShouldBranch(BranchCond::IfFalse, kMaxInt));

    EXPECT_FALSE(ShouldBranch(BranchCond::IfTrue, 0));
    EXPECT_TRUE(ShouldBranch(BranchCond::IfTrue, 1));
    EXPECT_TRUE(ShouldBranch(BranchCond::IfTrue, -1));
    EXPECT_TRUE(ShouldBranch(BranchCond::IfTrue, kMinInt));
    EXPECT_TRUE(ShouldBranch(BranchCond::IfTrue, kMaxInt));
}

TEST(TacInterpreterTest, CountsLabelStepsSeparatelyFromExecutableSteps) {
    const Var i{.name = "i", .id = 1};
    {
        const Program program{{
            CopyInst{.dst = i, .src = Int{0}},
            LabelInst{Label{0}},
            BinOpInst{.dst = i, .op = BinOp::Add, .lhs = i, .rhs = Int{1}},
            BinOpInst{.dst = Temp{0}, .op = BinOp::Gt, .lhs = Int{2}, .rhs = i},
            CondGotoInst{.cond = BranchCond::IfTrue, .value = Temp{0}, .target = Label{0}},
            LabelInst{Label{1}},
            PrintInst{i},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(program, out);
        EXPECT_EQ(res.status, InterpretStatus::Ok);
        EXPECT_EQ(res.steps_executed, 11U);
        EXPECT_EQ(res.label_steps, 3U);
        EXPECT_EQ(res.steps_executed - res.label_steps, 8U);
        EXPECT_EQ(out.str(), "2\n");
    }

    {
        const Program uninit_after_label{{
            LabelInst{Label{0}},
            PrintInst{i},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(uninit_after_label, out);
        EXPECT_EQ(res.status, InterpretStatus::UninitializedRead);
        EXPECT_EQ(res.steps_executed, 1U);
        EXPECT_EQ(res.label_steps, 1U);
        EXPECT_EQ(res.steps_executed - res.label_steps, 0U);
    }

    {
        const Program loop{{
            LabelInst{Label{0}},
            GotoInst{Label{0}},
        }};
        std::ostringstream out;
        const auto         res = InterpretTac(loop, out, {.step_limit = 5});
        EXPECT_EQ(res.status, InterpretStatus::StepLimitExceeded);
        EXPECT_EQ(res.steps_executed, 5U);
        EXPECT_EQ(res.label_steps, 3U);
        EXPECT_EQ(res.steps_executed - res.label_steps, 2U);
    }
}

}  // namespace
}  // namespace ir
