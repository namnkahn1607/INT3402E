#include "codegen/riscv.h"

#include <cassert>
#include <ostream>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace codegen {
namespace {
constexpr std::string_view kPrintRoutine = R"(
    .type __print_int, @function
__print_int:
    addi sp, sp, -16
    addi t0, sp, 15
    li t1, 10
    sb t1, 0(t0)  # newline

    slt t2, a0, zero
    beqz t2, .Lprint_digits
    neg a0, a0
.Lprint_digits:
    # The magnitude of INT_MIN is representable as an unsigned word.
    remu t3, a0, t1
    divu a0, a0, t1
    addi t3, t3, 48
    addi t0, t0, -1
    sb t3, 0(t0)
    bnez a0, .Lprint_digits

    beqz t2, .Lprint_write
    li t3, 45
    addi t0, t0, -1
    sb t3, 0(t0)
.Lprint_write:
    li a0, 1
    mv a1, t0
    addi a2, sp, 16
    sub a2, a2, t0
    li a7, 64  # write
    ecall
    addi sp, sp, 16
    ret
    .size __print_int, . - __print_int
)";

std::string SlotSymbol(const ir::Var& var) {
    return ".Lslot_var_" + var.name + "." + std::to_string(var.id);
}

std::string SlotSymbol(const ir::Temp& temp) { return ".Lslot_temp_" + std::to_string(temp.id); }

std::string LabelSymbol(ir::Label label) { return ".L" + std::to_string(label.id); }

class Emitter {
public:
    explicit Emitter(std::ostream& out) : out_{out} {}

    void Generate(const ir::Program& program) {
        // _start does not initialize gp. Keep addresses PC-relative at link time.
        out_ << "    .option norelax\n"
                "    .text\n"
                "    .globl _start\n"
                "    .type _start, @function\n"
                "_start:\n";
        for (const auto& instruction : program.instructions) {
            std::visit([this](const auto& inst) { Emit(inst); }, instruction);
        }
        out_ << "    li a0, 0\n"
                "    li a7, 93  # exit\n"
                "    ecall\n"
                "    .size _start, . - _start\n";
        out_ << kPrintRoutine;

        if (!slots_.empty()) {
            out_ << "\n    .bss\n"
                    "    .p2align 2\n";
            for (const auto& symbol : slots_) {
                out_ << symbol << ":\n    .zero 4\n";
            }
        }
        out_ << "\n    .section .note.GNU-stack,\"\",@progbits\n";
    }

private:
    void Address(std::string symbol) {
        const auto slot = slots_.insert(std::move(symbol)).first;
        out_ << "    lla t2, " << *slot << '\n';
    }

    void Load(const ir::Operand& operand, std::string_view reg) {
        std::visit(
            [&](const auto& value) {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, ir::Int>) {
                    out_ << "    li " << reg << ", " << std::to_string(value.value) << '\n';
                } else {
                    Address(SlotSymbol(value));
                    out_ << "    lw " << reg << ", 0(t2)\n";
                }
            },
            operand);
    }

    void Store(const ir::Place& place) {
        std::visit([this](const auto& slot) { Address(SlotSymbol(slot)); }, place);
        out_ << "    sw t0, 0(t2)\n";
    }

    void Emit(const ir::LabelInst& inst) { out_ << LabelSymbol(inst.label) << ":\n"; }

    void Emit(const ir::CopyInst& inst) {
        Load(inst.src, "t0");
        Store(inst.dst);
    }

    void Emit(const ir::BinOpInst& inst) {
        Load(inst.lhs, "t0");
        Load(inst.rhs, "t1");
        switch (inst.op) {
            case ir::BinOp::Add: out_ << "    add t0, t0, t1\n"; break;
            case ir::BinOp::Mul: out_ << "    mul t0, t0, t1\n"; break;
            case ir::BinOp::Eq: out_ << "    xor t0, t0, t1\n    seqz t0, t0\n"; break;
            case ir::BinOp::Gt: out_ << "    slt t0, t1, t0\n"; break;
            case ir::BinOp::Ge: out_ << "    slt t0, t0, t1\n    xori t0, t0, 1\n"; break;
            default: assert(false && "invalid TAC binary operation");
        }
        Store(inst.dst);
    }

    void Jump(ir::Label target) {
        // The AUIPC/JALR pair also reaches targets beyond JAL's range.
        out_ << "    jump " << LabelSymbol(target) << ", t2\n";
    }

    void Emit(const ir::GotoInst& inst) { Jump(inst.target); }

    void Emit(const ir::CondGotoInst& inst) {
        Load(inst.value, "t0");
        switch (inst.cond) {
            case ir::BranchCond::IfFalse: out_ << "    bnez t0, 1f\n"; break;
            case ir::BranchCond::IfTrue: out_ << "    beqz t0, 1f\n"; break;
            default: assert(false && "invalid TAC branch condition");
        }
        Jump(inst.target);
        out_ << "1:\n";
    }

    void Emit(const ir::PrintInst& inst) {
        Load(inst.value, "a0");
        out_ << "    call __print_int\n";
    }

    std::ostream&         out_;
    std::set<std::string> slots_;
};
}  // namespace

void GenerateRiscv(const ir::Program& program, std::ostream& out) {
    Emitter{out}.Generate(program);
}
}  // namespace codegen
