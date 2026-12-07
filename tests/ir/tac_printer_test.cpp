#include "ir/tac_printer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <ios>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "common/diagnostic.h"
#include "common/source.h"
#include "ir/tac.h"
#include "ir/tac_reader.h"
#include "lowering_test_helper.h"

namespace ir {
namespace {

std::string FormatTac(const Program& program) {
    std::ostringstream out;
    PrintTac(program, out);
    return out.str();
}

void ExpectRoundTrip(const Program& program) {
    const std::string       printed = FormatTac(program);
    common::DiagnosisEngine diag;
    const auto              parsed = ReadTac(printed, diag);
    EXPECT_TRUE(diag.Collected().empty());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(*parsed, program);
}

TEST(TacPrinterTest, EmptyProgramPrintsNothingAndRoundTrips) {
    const Program empty;
    EXPECT_EQ(FormatTac(empty), "");
    ExpectRoundTrip(empty);
}

TEST(TacPrinterTest, PrintsAllInstructionFormsOperandsAndOperators) {
    const Var     x{.name = "x", .id = 1};
    const Var     flag{.name = "flag", .id = 2};
    const Program program{{
        CopyInst{.dst = x, .src = Int{7}},
        CopyInst{.dst = Temp{0}, .src = x},
        CopyInst{.dst = flag, .src = Temp{0}},
        BinOpInst{.dst = Temp{1}, .op = BinOp::Add, .lhs = x, .rhs = Int{1}},
        BinOpInst{.dst = Temp{2}, .op = BinOp::Mul, .lhs = Temp{1}, .rhs = Temp{0}},
        BinOpInst{.dst = Temp{3}, .op = BinOp::Eq, .lhs = Int{0}, .rhs = Temp{2}},
        BinOpInst{.dst = Temp{4}, .op = BinOp::Gt, .lhs = Temp{1}, .rhs = x},
        BinOpInst{.dst = Temp{5}, .op = BinOp::Ge, .lhs = x, .rhs = Int{7}},
        CondGotoInst{.cond = BranchCond::IfFalse, .value = flag, .target = Label{0}},
        CondGotoInst{.cond = BranchCond::IfTrue, .value = Int{1}, .target = Label{1}},
        GotoInst{Label{1}},
        LabelInst{Label{0}},
        PrintInst{x},
        PrintInst{Temp{5}},
        PrintInst{Int{42}},
        LabelInst{Label{1}},
    }};

    constexpr std::string_view kExpected =
        "x.1 = 7\n"
        "t0 = x.1\n"
        "flag.2 = t0\n"
        "t1 = add x.1 1\n"
        "t2 = mul t1 t0\n"
        "t3 = eq 0 t2\n"
        "t4 = gt t1 x.1\n"
        "t5 = ge x.1 7\n"
        "ifFalse flag.2 goto L0\n"
        "ifTrue 1 goto L1\n"
        "goto L1\n"
        "L0:\n"
        "print x.1\n"
        "print t5\n"
        "print 42\n"
        "L1:\n";

    EXPECT_EQ(FormatTac(program), kExpected);
    ExpectRoundTrip(program);
}

TEST(TacPrinterTest, PrintsBoundaryIntegersMaxIdsAndCollidingVarNames) {
    constexpr auto kMinInt = std::numeric_limits<std::int32_t>::min();
    constexpr auto kMaxInt = std::numeric_limits<std::int32_t>::max();
    constexpr auto kMaxId  = std::numeric_limits<std::uint32_t>::max();

    const Var     var_t0{.name = "t0", .id = 1};
    const Var     var_l0{.name = "L0", .id = 2};
    const Var     var_add{.name = "add", .id = 3};
    const Var     var_if_false{.name = "ifFalse", .id = kMaxId};
    const Program program{{
        CopyInst{.dst = var_t0, .src = Int{kMinInt}},
        CopyInst{.dst = var_l0, .src = Int{kMaxInt}},
        CopyInst{.dst = var_add, .src = Int{0}},
        BinOpInst{.dst = Temp{kMaxId}, .op = BinOp::Add, .lhs = var_t0, .rhs = var_l0},
        CondGotoInst{.cond = BranchCond::IfFalse, .value = var_if_false, .target = Label{kMaxId}},
        PrintInst{Temp{kMaxId}},
        LabelInst{Label{kMaxId}},
    }};

    constexpr std::string_view kExpected =
        "t0.1 = -2147483648\n"
        "L0.2 = 2147483647\n"
        "add.3 = 0\n"
        "t4294967295 = add t0.1 L0.2\n"
        "ifFalse ifFalse.4294967295 goto L4294967295\n"
        "print t4294967295\n"
        "L4294967295:\n";

    EXPECT_EQ(FormatTac(program), kExpected);
    ExpectRoundTrip(program);
}

TEST(TacPrinterTest, IgnoresStreamBaseAndSignFlags) {
    const Program program{{
        CopyInst{.dst = Var{.name = "x", .id = 16}, .src = Int{42}},
        BinOpInst{.dst = Temp{255},
                  .op  = BinOp::Add,
                  .lhs = Var{.name = "x", .id = 16},
                  .rhs = Int{std::numeric_limits<std::int32_t>::min()}},
        CondGotoInst{.cond = BranchCond::IfTrue, .value = Temp{255}, .target = Label{10}},
        LabelInst{Label{10}},
    }};

    std::ostringstream out;
    out << std::hex << std::showbase << std::showpos << std::uppercase;
    PrintTac(program, out);

    constexpr std::string_view kExpected =
        "x.16 = 42\n"
        "t255 = add x.16 -2147483648\n"
        "ifTrue t255 goto L10\n"
        "L10:\n";

    EXPECT_EQ(out.str(), kExpected);
    ExpectRoundTrip(program);
}

TEST(TacPrinterTest, DocumentedEndToEndExampleMatchesSpecTextAndRoundTrips) {
    constexpr auto kSource = R"(
int x = 1 + 2 * 3;
bool flag = x >= 7 == true;
if (flag) {
    int x = 10;
    print(x);
} else {
    print(0);
}
for (int i = 0; 2 > i; i = i + 1) {
    do {
        x = x + 1;
    } while (x == 8);
}
print(x);
)";

    constexpr std::string_view kExpectedTac =
        "t0 = mul 2 3\n"
        "t1 = add 1 t0\n"
        "x.1 = t1\n"
        "t2 = ge x.1 7\n"
        "t3 = eq t2 1\n"
        "flag.2 = t3\n"
        "ifFalse flag.2 goto L0\n"
        "x.3 = 10\n"
        "print x.3\n"
        "goto L1\n"
        "L0:\n"
        "print 0\n"
        "L1:\n"
        "i.4 = 0\n"
        "L2:\n"
        "t4 = gt 2 i.4\n"
        "ifFalse t4 goto L3\n"
        "L4:\n"
        "t5 = add x.1 1\n"
        "x.1 = t5\n"
        "t6 = eq x.1 8\n"
        "ifTrue t6 goto L4\n"
        "t7 = add i.4 1\n"
        "i.4 = t7\n"
        "goto L2\n"
        "L3:\n"
        "print x.1\n";

    const Program lowered = ir::test::LowerSource(kSource);
    EXPECT_EQ(FormatTac(lowered), kExpectedTac);
    ExpectRoundTrip(lowered);
}

TEST(TacPrinterTest, RoundTripsLoweringForComplexControlFlowAndShadowing) {
    constexpr auto kSource = R"(
int t0;
bool L0;
if (L0) {}
int add = 1;
int goto = 2;
bool ifFalse = add >= 1;
bool ifTrue = false;
if (ifFalse) {
    int add = 10;
    do {
        add = add + 1;
    } while (12 > add);
    print(add);
} else {
    print(goto);
}
for (int i = 0; 2 > i; i = i + 1) {
    {
        int i = 99;
        print(i);
    }
    print(i);
}
for (t0 = 0; 1 > t0; t0 = t0 + 1) {
    print(t0);
}
print(ifTrue);
)";

    const Program lowered = ir::test::LowerSource(kSource);
    ExpectRoundTrip(lowered);
}

TEST(TacPrinterTest, RoundTripsAllCorpusFixtures) {
    std::vector<std::filesystem::path> fixtures;
    for (const auto& entry : std::filesystem::recursive_directory_iterator{INT3402E_CORPUS_DIR}) {
        if (entry.is_regular_file() && entry.path().extension() == ".cpp") {
            fixtures.push_back(entry.path());
        }
    }
    std::ranges::sort(fixtures);
    ASSERT_FALSE(fixtures.empty());

    for (const auto& path : fixtures) {
        SCOPED_TRACE(path.filename().string());
        common::DiagnosisEngine diag;
        const auto              loaded = common::LoadSource(path.string(), diag);
        EXPECT_TRUE(diag.Collected().empty());
        ASSERT_TRUE(loaded.has_value());

        const Program lowered = ir::test::LowerSource(loaded->text);
        ExpectRoundTrip(lowered);
    }
}

}  // namespace
}  // namespace ir
