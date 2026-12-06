#include "codegen/riscv.h"

#include <gtest/gtest.h>

#include <sstream>
#include <string>

#include "ir/tac_reader.h"

namespace codegen {
namespace {
TEST(RiscvCodegen, GivesDistinctAndRepeatedPlacesOneAlignedWordEach) {
    common::DiagnosisEngine diag;
    const auto              program = ir::ReadTac(
        "a.0 = 3\na0.0 = a.0\nt0.1 = a0.0\nt0 = t0.1\n"
        "t0 = add t0 t0.1\nprint t0",
        diag);
    ASSERT_TRUE(program);
    std::ostringstream out;
    GenerateRiscv(*program, out);

    const auto assembly = out.str();
    const auto bss      = assembly.find("    .bss\n");
    ASSERT_NE(bss, std::string::npos);
    const auto end = assembly.find("    .section", bss);
    ASSERT_NE(end, std::string::npos);
    EXPECT_EQ(assembly.substr(bss, end - bss),
              "    .bss\n"
              "    .p2align 2\n"
              ".Lslot_temp_0:\n    .zero 4\n"
              ".Lslot_var_a.0:\n    .zero 4\n"
              ".Lslot_var_a0.0:\n    .zero 4\n"
              ".Lslot_var_t0.1:\n    .zero 4\n\n");
}

TEST(RiscvCodegen, HandlesAliasedOperandsAndEmitsSignedComparisons) {
    common::DiagnosisEngine diag;
    const auto              program = ir::ReadTac(
        "x.1 = -2147483648\nx.1 = add x.1 x.1\n"
        "t0 = mul x.1 4\nt1 = eq 1 1\n"
        "t2 = gt 2147483647 -2147483648\n"
        "t3 = ge -2147483648 2147483647\nprint t3",
        diag);
    ASSERT_TRUE(program);
    std::ostringstream out;
    GenerateRiscv(*program, out);

    const auto assembly = out.str();
    EXPECT_NE(assembly.find("    li t3, -2147483648\n"
                            "    add t3, t3, t3\n"
                            "    li t1, 4\n"
                            "    mul t4, t3, t1\n"),
              std::string::npos);
    EXPECT_NE(assembly.find("    li t0, 1\n    li t1, 1\n"
                            "    xor t5, t0, t1\n    seqz t5, t5\n"),
              std::string::npos);
    EXPECT_NE(assembly.find("    li t0, 2147483647\n    li t1, -2147483648\n"
                            "    slt t6, t1, t0\n"),
              std::string::npos);
    EXPECT_NE(assembly.find("    slt t3, t0, t1\n    xori t3, t3, 1\n"), std::string::npos);
}

TEST(RiscvCodegen, ReusesTheRegisterOfAnIntermediateResult) {
    common::DiagnosisEngine diag;
    const auto program = ir::ReadTac("x.1 = 6\nt0 = mul x.1 7\nt1 = add t0 1\nprint t1", diag);
    ASSERT_TRUE(program);
    std::ostringstream out;
    GenerateRiscv(*program, out);

    const auto assembly = out.str();
    EXPECT_NE(assembly.find("    mul t4, t3, t1\n"
                            "    li t1, 1\n"
                            "    add t5, t4, t1\n"
                            "    mv a0, t5\n"),
              std::string::npos);
    EXPECT_EQ(assembly.find("    lw "), std::string::npos);
}

TEST(RiscvCodegen, FlushesDirtyValuesBeforeJumpAndReloadsAfterTheLabel) {
    common::DiagnosisEngine diag;
    const auto program = ir::ReadTac("x.1 = 42\nifTrue x.1 goto L0\nL0:\nprint x.1", diag);
    ASSERT_TRUE(program);
    std::ostringstream out;
    GenerateRiscv(*program, out);

    const auto assembly = out.str();
    EXPECT_NE(assembly.find("    li t3, 42\n    lla t2, .Lslot_var_x.1\n"
                            "    sw t3, 0(t2)\n    beqz t3, 1f\n"),
              std::string::npos);
    EXPECT_NE(assembly.find(".L0:\n    lla t2, .Lslot_var_x.1\n    lw t3, 0(t2)\n"
                            "    mv a0, t3\n    call __print_int\n"),
              std::string::npos);
}

TEST(RiscvCodegen, UsesLongJumpsAndPlacesTrailingLabelBeforeExit) {
    common::DiagnosisEngine diag;
    const auto              program = ir::ReadTac(
        "L0:\nifFalse 0 goto L4294967295\nifTrue -1 goto L0\n"
        "goto L4294967295\nL4294967295:",
        diag);
    ASSERT_TRUE(program);
    std::ostringstream out;
    GenerateRiscv(*program, out);

    const auto assembly = out.str();
    EXPECT_NE(assembly.find(".L0:\n    li t0, 0\n    bnez t0, 1f\n"
                            "    jump .L4294967295, t2\n1:\n"),
              std::string::npos);
    EXPECT_NE(assembly.find("    li t0, -1\n    beqz t0, 1f\n    jump .L0, t2\n1:\n"),
              std::string::npos);
    EXPECT_NE(assembly.find("    jump .L4294967295, t2\n.L4294967295:\n    li a0, 0\n"),
              std::string::npos);
}

TEST(RiscvCodegen, EmptyProgramEntersAndExitsBeforePrintRoutine) {
    std::ostringstream out;
    GenerateRiscv(ir::Program{}, out);

    const auto assembly = out.str();
    const auto exit  = assembly.find("_start:\n    li a0, 0\n    li a7, 93  # exit\n    ecall\n");
    const auto print = assembly.find("__print_int:\n");
    ASSERT_NE(exit, std::string::npos);
    ASSERT_NE(print, std::string::npos);
    EXPECT_LT(exit, print);
    EXPECT_NE(assembly.find("    remu t3, a0, t1\n    divu a0, a0, t1\n", print),
              std::string::npos);
    EXPECT_EQ(assembly.find("    .bss\n"), std::string::npos);
}
}  // namespace
}  // namespace codegen
