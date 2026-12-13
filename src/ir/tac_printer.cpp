#include "ir/tac_printer.h"

#include <array>
#include <charconv>
#include <concepts>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <ostream>
#include <string_view>
#include <system_error>
#include <variant>

namespace ir {

namespace {

// Internal compiler error.
[[noreturn]] void Ice(const char* message) {
    std::cerr << "ICE: " << message << '\n';
    std::abort();
}

template <typename T>
    requires std::same_as<T, std::int32_t> || std::same_as<T, std::uint32_t>
void WriteDecimal(T value, std::ostream& out) {
    std::array<char, 16> buffer{};
    const auto [ptr, ec] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (ec != std::errc{}) Ice("failed to format TAC integer");
    out.write(buffer.data(), static_cast<std::streamsize>(ptr - buffer.data()));
}

std::string_view BinOpName(BinOp op) {
    switch (op) {
        case BinOp::Add: return "add";
        case BinOp::Mul: return "mul";
        case BinOp::Eq: return "eq";
        case BinOp::Gt: return "gt";
        case BinOp::Ge: return "ge";
    }
    Ice("unhandled BinOp in TAC printer");
}

std::string_view BranchCondName(BranchCond cond) {
    switch (cond) {
        case BranchCond::IfFalse: return "ifFalse";
        case BranchCond::IfTrue: return "ifTrue";
    }
    Ice("unhandled BranchCond in TAC printer");
}

void PrintLabel(Label label, std::ostream& out) {
    out.put('L');
    WriteDecimal(label.id, out);
}

struct ValuePrinter {
    std::ostream& out;

    void operator()(const Var& var) const {
        out << var.name;
        out.put('.');
        WriteDecimal(var.id, out);
    }

    void operator()(Temp temp) const {
        out.put('t');
        WriteDecimal(temp.id, out);
    }

    void operator()(Int literal) const { WriteDecimal(literal.value, out); }
};

void PrintPlace(const Place& place, std::ostream& out) { std::visit(ValuePrinter{out}, place); }

void PrintOperand(const Operand& operand, std::ostream& out) {
    std::visit(ValuePrinter{out}, operand);
}

struct InstPrinter {
    std::ostream& out;

    void operator()(const LabelInst& inst) const {
        PrintLabel(inst.label, out);
        out << ":\n";
    }

    void operator()(const CopyInst& inst) const {
        PrintPlace(inst.dst, out);
        out << " = ";
        PrintOperand(inst.src, out);
        out.put('\n');
    }

    void operator()(const BinOpInst& inst) const {
        PrintPlace(inst.dst, out);
        out << " = " << BinOpName(inst.op) << ' ';
        PrintOperand(inst.lhs, out);
        out.put(' ');
        PrintOperand(inst.rhs, out);
        out.put('\n');
    }

    void operator()(const GotoInst& inst) const {
        out << "goto ";
        PrintLabel(inst.target, out);
        out.put('\n');
    }

    void operator()(const CondGotoInst& inst) const {
        out << BranchCondName(inst.cond) << ' ';
        PrintOperand(inst.value, out);
        out << " goto ";
        PrintLabel(inst.target, out);
        out.put('\n');
    }

    void operator()(const PrintInst& inst) const {
        out << "print ";
        PrintOperand(inst.value, out);
        out.put('\n');
    }
};

}  // namespace

void PrintTac(const Program& program, std::ostream& out) {
    const InstPrinter printer{out};
    for (const auto& inst : program.instructions) {
        std::visit(printer, inst);
    }
}

}  // namespace ir
