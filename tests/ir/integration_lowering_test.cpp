#include <gtest/gtest.h>

#include <string_view>

#include "common/diagnostic.h"
#include "ir/tac.h"
#include "ir/tac_reader.h"
#include "lowering_test_helper.h"

namespace ir {
namespace {

using ir::test::LowerSource;

Program ParseExpectedTac(std::string_view tac_text) {
    common::DiagnosisEngine diag;
    const auto              program = ReadTac(tac_text, diag);
    EXPECT_TRUE(diag.Collected().empty());
    EXPECT_TRUE(program.has_value());
    return program.value_or(Program{});
}

TEST(IntegrationLoweringTest, DocumentedEndToEndExampleMatchesReadTac) {
    constexpr auto source = R"(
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

    constexpr auto expected_tac = R"(
# int x = 1 + 2 * 3;
t0 = mul 2 3
t1 = add 1 t0
x.1 = t1

# bool flag = x >= 7 == true;
t2 = ge x.1 7
t3 = eq t2 1
flag.2 = t3

# if (flag) { int x = 10; print(x); } else { print(0); }
ifFalse flag.2 goto L0
x.3 = 10
print x.3
goto L1
L0:
print 0
L1:

# for (int i = 0; 2 > i; i = i + 1) { ... }
i.4 = 0
L2:
t4 = gt 2 i.4
ifFalse t4 goto L3
L4:
t5 = add x.1 1
x.1 = t5
t6 = eq x.1 8
ifTrue t6 goto L4
t7 = add i.4 1
i.4 = t7
goto L2
L3:

# print(x);
print x.1
)";

    EXPECT_EQ(LowerSource(source), ParseExpectedTac(expected_tac));
}

TEST(IntegrationLoweringTest, TacNamespaceCollidingIdentifiersMatchReadTac) {
    constexpr auto source = R"(
int t0 = 1;
int L0 = 2;
int add = t0 + L0;
int mul = add * 2;
bool eq = mul > 5;
bool gt = mul >= 6;
bool ge = eq == gt;
int goto = 0;
bool ifFalse = ge;
bool ifTrue = false;
if (ifFalse) {
    print(goto);
} else {
    print(ifTrue);
}
)";

    constexpr auto expected_tac = R"(
t0.1 = 1
L0.2 = 2
t0 = add t0.1 L0.2
add.3 = t0
t1 = mul add.3 2
mul.4 = t1
t2 = gt mul.4 5
eq.5 = t2
t3 = ge mul.4 6
gt.6 = t3
t4 = eq eq.5 gt.6
ge.7 = t4
goto.8 = 0
ifFalse.9 = ge.7
ifTrue.10 = 0
ifFalse ifFalse.9 goto L0
print goto.8
goto L1
L0:
print ifTrue.10
L1:
)";

    EXPECT_EQ(LowerSource(source), ParseExpectedTac(expected_tac));
}

TEST(IntegrationLoweringTest, DeepShadowingControlFlowAndBoundaryLiteralsMatchReadTac) {
    constexpr auto source = R"(
int max = 2147483647;
int zero;
bool flag;
if (flag) {}
if (zero == 0) {
    int zero = 1;
    do {
        zero = zero + 1;
    } while (3 > zero);
    print(zero);
} else {
    print(max);
}
for (int i = 0; 2 > i; i = i + 1) {
    {
        int i = 99;
        print(i);
    }
    print(i);
}
for (zero = 0; 1 > zero; zero = zero + 1) {
    print(zero);
}
)";

    constexpr auto expected_tac = R"(
max.1 = 2147483647
zero.2 = 0
flag.3 = 0
ifFalse flag.3 goto L0
L0:
t0 = eq zero.2 0
ifFalse t0 goto L1
zero.4 = 1
L3:
t1 = add zero.4 1
zero.4 = t1
t2 = gt 3 zero.4
ifTrue t2 goto L3
print zero.4
goto L2
L1:
print max.1
L2:
i.5 = 0
L4:
t3 = gt 2 i.5
ifFalse t3 goto L5
i.6 = 99
print i.6
print i.5
t4 = add i.5 1
i.5 = t4
goto L4
L5:
zero.2 = 0
L6:
t5 = gt 1 zero.2
ifFalse t5 goto L7
print zero.2
t6 = add zero.2 1
zero.2 = t6
goto L6
L7:
)";

    EXPECT_EQ(LowerSource(source), ParseExpectedTac(expected_tac));
}

TEST(IntegrationLoweringTest, LowerIsStatelessAcrossRepeatedInvocations) {
    constexpr auto source = R"(
int x = 1 + 2;
if (x == 3) {
    print(x);
}
)";
    const Program  first  = LowerSource(source);
    const Program  second = LowerSource(source);
    EXPECT_EQ(first, second);
}

}  // namespace
}  // namespace ir
