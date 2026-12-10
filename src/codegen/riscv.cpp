#include "codegen/riscv.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <limits>
#include <map>
#include <optional>
#include <ostream>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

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

bool EndsBlock(const ir::Instruction& instruction) {
    return std::holds_alternative<ir::GotoInst>(instruction) ||
           std::holds_alternative<ir::CondGotoInst>(instruction);
}

// t0 and t1 materialize literals; t2 is reserved for addresses and long jumps.
constexpr std::array<std::string_view, 4> kRegisters{"t3", "t4", "t5", "t6"};

struct RegisterValue {
    ir::Place place;
    bool      dirty = false;
};

struct Access {
    std::size_t instruction;
    bool        write;
};

class Emitter {
public:
    explicit Emitter(std::ostream& out) : out_{out} {}

    void Generate(const ir::Program& program, AssemblyFormat format) {
        const bool standalone = format == AssemblyFormat::Standalone;
        // _start does not initialize gp. Keep addresses PC-relative at link time.
        if (standalone) out_ << "    .option norelax\n";
        out_ << "    .text\n";
        if (standalone) {
            out_ << "    .globl _start\n"
                    "    .type _start, @function\n"
                    "_start:\n";
        }
        auto remaining = std::span{program.instructions};
        while (!remaining.empty()) {
            std::size_t size = 1;
            while (size < remaining.size() && !EndsBlock(remaining[size - 1]) &&
                   !std::holds_alternative<ir::LabelInst>(remaining[size])) {
                ++size;
            }
            EmitBlock(remaining.first(size));
            remaining = remaining.subspan(size);
        }
        if (standalone) {
            out_ << "    li a0, 0\n"
                    "    li a7, 93  # exit\n"
                    "    ecall\n"
                    "    .size _start, . - _start\n";
            out_ << kPrintRoutine;
        }

        if (!slots_.empty()) {
            out_ << "\n    .bss\n"
                    "    .p2align 2\n";
            for (const auto& symbol : slots_) {
                out_ << symbol << ":\n    .zero 4\n";
            }
        }
        if (standalone) out_ << "\n    .section .note.GNU-stack,\"\",@progbits\n";
    }

private:
    void EmitBlock(std::span<const ir::Instruction> block) {
        accesses_.clear();
        for (std::size_t index = 0; index < block.size(); ++index) {
            const auto read = [&](const ir::Operand& operand) {
                std::visit(
                    [&](const auto& value) {
                        if constexpr (!std::is_same_v<std::decay_t<decltype(value)>, ir::Int>) {
                            accesses_[ir::Place{value}].push_back(
                                {.instruction = index, .write = false});
                        }
                    },
                    operand);
            };
            std::visit(
                [&](const auto& inst) {
                    using Inst = std::decay_t<decltype(inst)>;
                    if constexpr (std::is_same_v<Inst, ir::CopyInst>) {
                        read(inst.src);
                        accesses_[inst.dst].push_back({index, true});
                    } else if constexpr (std::is_same_v<Inst, ir::BinOpInst>) {
                        read(inst.lhs);
                        read(inst.rhs);
                        accesses_[inst.dst].push_back({index, true});
                    } else if constexpr (std::is_same_v<Inst, ir::CondGotoInst> ||
                                         std::is_same_v<Inst, ir::PrintInst>) {
                        read(inst.value);
                    }
                },
                block[index]);
        }
        for (instruction_ = 0; instruction_ < block.size(); ++instruction_) {
            std::visit([this](const auto& inst) { Emit(inst); }, block[instruction_]);
        }
        FlushRegisters();
    }

    [[nodiscard]] std::optional<std::size_t> FindRegister(const ir::Place& place) const {
        for (std::size_t index = 0; index < registers_.size(); ++index) {
            if (registers_[index] && registers_[index]->place == place) return index;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::size_t NextRead(const ir::Place& place) const {
        const auto& accesses = accesses_.at(place);
        const auto  next =
            std::ranges::lower_bound(accesses, instruction_, {}, &Access::instruction);
        // A write kills the current value even if the same place is read later.
        if (next == accesses.end() || next->write) return std::numeric_limits<std::size_t>::max();
        return next->instruction;
    }

    std::size_t Allocate(const ir::Place& place, std::string_view pinned_lhs = {},
                         std::string_view pinned_rhs = {}) {
        std::optional<std::size_t> victim;
        std::size_t                farthest = 0;
        for (std::size_t index = 0; index < registers_.size(); ++index) {
            if (kRegisters[index] == pinned_lhs || kRegisters[index] == pinned_rhs) continue;
            if (!registers_[index]) {
                victim = index;
                break;
            }
            const auto next = NextRead(registers_[index]->place);
            if (!victim || next > farthest ||
                (next == farthest && registers_[*victim]->dirty && !registers_[index]->dirty)) {
                victim   = index;
                farthest = next;
            }
        }
        assert(victim && "at most two operands can pin registers");
        WriteBack(*victim);
        registers_[*victim] = RegisterValue{.place = place};
        return *victim;
    }

    void Address(const ir::Place& place) {
        const auto slot =
            slots_.insert(std::visit([](const auto& value) { return SlotSymbol(value); }, place))
                .first;
        out_ << "    lla t2, " << *slot << '\n';
    }

    std::string_view Read(const ir::Operand& operand, std::string_view scratch,
                          std::string_view pinned = {}) {
        return std::visit(
            [&](const auto& value) -> std::string_view {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, ir::Int>) {
                    out_ << "    li " << scratch << ", " << std::to_string(value.value) << '\n';
                    return scratch;
                } else {
                    const ir::Place place{value};
                    if (const auto resident = FindRegister(place)) return kRegisters[*resident];
                    const auto reg = kRegisters[Allocate(place, pinned)];
                    Address(place);
                    out_ << "    lw " << reg << ", 0(t2)\n";
                    return reg;
                }
            },
            operand);
    }

    std::string_view Define(const ir::Place& place, std::string_view pinned_lhs = {},
                            std::string_view pinned_rhs = {}) {
        const auto resident      = FindRegister(place);
        const auto index         = resident ? *resident : Allocate(place, pinned_lhs, pinned_rhs);
        registers_[index]->dirty = true;
        return kRegisters[index];
    }

    void WriteBack(std::size_t index) {
        const auto& resident = registers_[index];
        if (!resident || !resident->dirty) return;
        Address(resident->place);
        out_ << "    sw " << kRegisters[index] << ", 0(t2)\n";
    }

    void FlushRegisters() {
        for (std::size_t index = 0; index < registers_.size(); ++index) {
            WriteBack(index);
            registers_[index].reset();
        }
    }

    void Emit(const ir::LabelInst& inst) { out_ << LabelSymbol(inst.label) << ":\n"; }

    void Emit(const ir::CopyInst& inst) {
        if (const auto* literal = std::get_if<ir::Int>(&inst.src)) {
            const auto dst = Define(inst.dst);
            out_ << "    li " << dst << ", " << std::to_string(literal->value) << '\n';
            return;
        }
        const auto src = Read(inst.src, "t0");
        const auto dst = Define(inst.dst, src);
        if (dst != src) out_ << "    mv " << dst << ", " << src << '\n';
    }

    void Emit(const ir::BinOpInst& inst) {
        const auto lhs = Read(inst.lhs, "t0");
        const auto rhs = Read(inst.rhs, "t1", lhs);
        const auto dst = Define(inst.dst, lhs, rhs);
        switch (inst.op) {
            case ir::BinOp::Add:
                out_ << "    add " << dst << ", " << lhs << ", " << rhs << '\n';
                break;
            case ir::BinOp::Mul:
                out_ << "    mul " << dst << ", " << lhs << ", " << rhs << '\n';
                break;
            case ir::BinOp::Eq:
                out_ << "    xor " << dst << ", " << lhs << ", " << rhs << '\n'
                     << "    seqz " << dst << ", " << dst << '\n';
                break;
            case ir::BinOp::Gt:
                out_ << "    slt " << dst << ", " << rhs << ", " << lhs << '\n';
                break;
            case ir::BinOp::Ge:
                out_ << "    slt " << dst << ", " << lhs << ", " << rhs << '\n'
                     << "    xori " << dst << ", " << dst << ", 1\n";
                break;
            default: assert(false && "invalid TAC binary operation");
        }
    }

    void Jump(ir::Label target) {
        // The AUIPC/JALR pair also reaches targets beyond JAL's range.
        out_ << "    jump " << LabelSymbol(target) << ", t2\n";
    }

    void Emit(const ir::GotoInst& inst) {
        FlushRegisters();
        Jump(inst.target);
    }

    void Emit(const ir::CondGotoInst& inst) {
        const auto condition = Read(inst.value, "t0");
        // Stores must run on both edges; flushing only clobbers t2.
        FlushRegisters();
        switch (inst.cond) {
            case ir::BranchCond::IfFalse: out_ << "    bnez " << condition << ", 1f\n"; break;
            case ir::BranchCond::IfTrue: out_ << "    beqz " << condition << ", 1f\n"; break;
            default: assert(false && "invalid TAC branch condition");
        }
        Jump(inst.target);
        out_ << "1:\n";
    }

    void Emit(const ir::PrintInst& inst) {
        const auto value = Read(inst.value, "a0");
        if (value != "a0") out_ << "    mv a0, " << value << '\n';
        FlushRegisters();
        out_ << "    call __print_int\n";
    }

    std::ostream&                                               out_;
    std::set<std::string>                                       slots_;
    std::array<std::optional<RegisterValue>, kRegisters.size()> registers_{};
    std::map<ir::Place, std::vector<Access>>                    accesses_;
    std::size_t                                                 instruction_ = 0;
};

}  // namespace

void GenerateRiscv(const ir::Program& program, std::ostream& out, AssemblyFormat format) {
    Emitter{out}.Generate(program, format);
}

}  // namespace codegen
