#include "ir/tac_interpreter.h"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <variant>

namespace ir {
namespace {

// Internal compiler error.
[[noreturn]] void Ice(const char* message) {
    std::cerr << "ICE: " << message << '\n';
    std::abort();
}

// Standalone TAC allows distinct variables with identical IDs (e.g., `a.0` and `a0.0`),
// so variable slots must be keyed by both name and ID.
struct VarHash {
    std::size_t operator()(const Var& var) const noexcept {
        const std::size_t name_hash = std::hash<std::string_view>{}(var.name);
        const std::size_t id_hash   = std::hash<std::uint32_t>{}(var.id);
        return name_hash ^ (id_hash + 0x9e3779b9U + (name_hash << 6U) + (name_hash >> 2U));
    }
};

std::string FormatVar(const Var& var) { return var.name + '.' + std::to_string(var.id); }

std::string FormatTemp(Temp temp) { return 't' + std::to_string(temp.id); }

std::string FormatLabel(Label label) { return 'L' + std::to_string(label.id); }

bool ShouldBranch(BranchCond cond, std::int32_t value) {
    switch (cond) {
        case BranchCond::IfFalse: return value == 0;
        case BranchCond::IfTrue: return value != 0;
    }
    Ice("unhandled BranchCond in TAC interpreter");
}

bool WriteDecimalLine(std::int32_t value, std::ostream& out) {
    std::array<char, 16> buffer{};
    const auto [ptr, ec] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (ec != std::errc{}) Ice("failed to format TAC integer");
    out.write(buffer.data(), static_cast<std::streamsize>(ptr - buffer.data()));
    out.put('\n');
    return static_cast<bool>(out);
}

std::int32_t EvalBinOp(BinOp op, std::int32_t lhs, std::int32_t rhs) {
    switch (op) {
        case BinOp::Add:
            return static_cast<std::int32_t>(static_cast<std::uint32_t>(lhs) +
                                             static_cast<std::uint32_t>(rhs));
        case BinOp::Mul:
            return static_cast<std::int32_t>(static_cast<std::uint32_t>(lhs) *
                                             static_cast<std::uint32_t>(rhs));
        case BinOp::Eq: return lhs == rhs ? 1 : 0;
        case BinOp::Gt: return lhs > rhs ? 1 : 0;
        case BinOp::Ge: return lhs >= rhs ? 1 : 0;
    }
    Ice("unhandled BinOp in TAC interpreter");
}

class Interpreter {
public:
    Interpreter(const Program& program, std::ostream& out, InterpretOptions options)
        : program_{program}, out_{out}, options_{options} {}

    InterpretResult Run() {
        if (auto err = IndexAndValidateLabels()) return *err;

        std::size_t   pc    = 0;
        std::uint64_t steps = 0;

        while (pc < program_.instructions.size()) {
            if (steps >= options_.step_limit) {
                return InterpretResult{
                    .status         = InterpretStatus::StepLimitExceeded,
                    .steps_executed = steps,
                    .pc             = pc,
                    .message        = "instruction step limit exceeded",
                };
            }

            std::optional<InterpretResult> failure;
            std::visit(
                [this, &pc, steps, &failure](const auto& inst) {
                    using T = std::decay_t<decltype(inst)>;
                    if constexpr (std::is_same_v<T, LabelInst>) {
                        ++pc;
                    } else if constexpr (std::is_same_v<T, CopyInst>) {
                        std::string error_message;
                        const auto  val = ReadOperand(inst.src, error_message);
                        if (!val) {
                            failure = InterpretResult{
                                .status         = InterpretStatus::UninitializedRead,
                                .steps_executed = steps,
                                .pc             = pc,
                                .message        = std::move(error_message),
                            };
                            return;
                        }
                        WritePlace(inst.dst, *val);
                        ++pc;
                    } else if constexpr (std::is_same_v<T, BinOpInst>) {
                        std::string error_message;
                        const auto  lhs = ReadOperand(inst.lhs, error_message);
                        if (!lhs) {
                            failure = InterpretResult{
                                .status         = InterpretStatus::UninitializedRead,
                                .steps_executed = steps,
                                .pc             = pc,
                                .message        = std::move(error_message),
                            };
                            return;
                        }
                        const auto rhs = ReadOperand(inst.rhs, error_message);
                        if (!rhs) {
                            failure = InterpretResult{
                                .status         = InterpretStatus::UninitializedRead,
                                .steps_executed = steps,
                                .pc             = pc,
                                .message        = std::move(error_message),
                            };
                            return;
                        }
                        WritePlace(inst.dst, EvalBinOp(inst.op, *lhs, *rhs));
                        ++pc;
                    } else if constexpr (std::is_same_v<T, PrintInst>) {
                        std::string error_message;
                        const auto  val = ReadOperand(inst.value, error_message);
                        if (!val) {
                            failure = InterpretResult{
                                .status         = InterpretStatus::UninitializedRead,
                                .steps_executed = steps,
                                .pc             = pc,
                                .message        = std::move(error_message),
                            };
                            return;
                        }
                        if (!WriteDecimalLine(*val, out_)) {
                            failure = InterpretResult{
                                .status         = InterpretStatus::OutputError,
                                .steps_executed = steps,
                                .pc             = pc,
                                .message        = "failed to write print output",
                            };
                            return;
                        }
                        ++pc;
                    } else if constexpr (std::is_same_v<T, GotoInst>) {
                        pc = labels_.at(inst.target.id);
                    } else if constexpr (std::is_same_v<T, CondGotoInst>) {
                        std::string error_message;
                        const auto  val = ReadOperand(inst.value, error_message);
                        if (!val) {
                            failure = InterpretResult{
                                .status         = InterpretStatus::UninitializedRead,
                                .steps_executed = steps,
                                .pc             = pc,
                                .message        = std::move(error_message),
                            };
                            return;
                        }
                        if (ShouldBranch(inst.cond, *val)) {
                            pc = labels_.at(inst.target.id);
                        } else {
                            ++pc;
                        }
                    }
                },
                program_.instructions[pc]);

            if (failure) return *failure;
            ++steps;
        }

        return InterpretResult{
            .status         = InterpretStatus::Ok,
            .steps_executed = steps,
            .pc             = pc,
            .message        = {},
        };
    }

private:
    std::optional<InterpretResult> IndexAndValidateLabels() {
        for (std::size_t idx = 0; idx < program_.instructions.size(); ++idx) {
            if (const auto* label_inst = std::get_if<LabelInst>(&program_.instructions[idx])) {
                const auto [_, inserted] = labels_.try_emplace(label_inst->label.id, idx);
                if (!inserted) {
                    return InterpretResult{
                        .status         = InterpretStatus::DuplicateLabel,
                        .steps_executed = 0,
                        .pc             = idx,
                        .message = "duplicate TAC label '" + FormatLabel(label_inst->label) + "'",
                    };
                }
            }
        }

        for (std::size_t idx = 0; idx < program_.instructions.size(); ++idx) {
            std::optional<Label> target;
            if (const auto* goto_inst = std::get_if<GotoInst>(&program_.instructions[idx])) {
                target = goto_inst->target;
            } else if (const auto* cond_inst =
                           std::get_if<CondGotoInst>(&program_.instructions[idx])) {
                target = cond_inst->target;
            }
            if (target && !labels_.contains(target->id)) {
                return InterpretResult{
                    .status         = InterpretStatus::UndefinedLabel,
                    .steps_executed = 0,
                    .pc             = idx,
                    .message        = "undefined TAC label '" + FormatLabel(*target) + "'",
                };
            }
        }

        return std::nullopt;
    }

    std::optional<std::int32_t> ReadOperand(const Operand& operand,
                                            std::string&   error_message) const {
        return std::visit(
            [this, &error_message](const auto& slot) -> std::optional<std::int32_t> {
                using T = std::decay_t<decltype(slot)>;
                if constexpr (std::is_same_v<T, Int>) {
                    return slot.value;
                } else if constexpr (std::is_same_v<T, Var>) {
                    const auto it = vars_.find(slot);
                    if (it == vars_.end()) {
                        error_message =
                            "read from uninitialized variable '" + FormatVar(slot) + "'";
                        return std::nullopt;
                    }
                    return it->second;
                } else if constexpr (std::is_same_v<T, Temp>) {
                    const auto it = temps_.find(slot.id);
                    if (it == temps_.end()) {
                        error_message =
                            "read from uninitialized temporary '" + FormatTemp(slot) + "'";
                        return std::nullopt;
                    }
                    return it->second;
                }
            },
            operand);
    }

    void WritePlace(const Place& place, std::int32_t value) {
        std::visit(
            [this, value](const auto& slot) {
                using T = std::decay_t<decltype(slot)>;
                if constexpr (std::is_same_v<T, Var>) {
                    vars_.insert_or_assign(slot, value);
                } else if constexpr (std::is_same_v<T, Temp>) {
                    temps_.insert_or_assign(slot.id, value);
                }
            },
            place);
    }

    const Program&                                  program_;
    std::ostream&                                   out_;
    InterpretOptions                                options_;
    std::unordered_map<Var, std::int32_t, VarHash>  vars_;
    std::unordered_map<std::uint32_t, std::int32_t> temps_;
    std::unordered_map<std::uint32_t, std::size_t>  labels_;
};

}  // namespace

InterpretResult InterpretTac(const Program& program, std::ostream& out, InterpretOptions options) {
    return Interpreter{program, out, options}.Run();
}

}  // namespace ir
