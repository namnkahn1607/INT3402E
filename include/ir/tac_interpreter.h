#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <string>

#include "ir/tac.h"

namespace ir {

enum class InterpretStatus : std::uint8_t {
    Ok,
    UninitializedRead,
    StepLimitExceeded,
    DuplicateLabel,
    UndefinedLabel,
    OutputError,
};

struct InterpretOptions {
    std::uint64_t step_limit = 1'000'000;
};

// `steps_executed` counts completed instruction dispatches (including `LabelInst`).
// `label_steps` counts `LabelInst` dispatches included in `steps_executed`, so
// non-label dynamic steps are `steps_executed - label_steps`.
// On failure, `pc` is the index of the faulting instruction; on `Ok`, it equals
// `program.instructions.size()`.
struct InterpretResult {
    InterpretStatus status         = InterpretStatus::Ok;
    std::uint64_t   steps_executed = 0;
    std::uint64_t   label_steps    = 0;
    std::size_t     pc             = 0;
    std::string     message;
};

// Executes an in-memory TAC program directly.
[[nodiscard]] InterpretResult InterpretTac(const Program& program, std::ostream& out,
                                           InterpretOptions options = {});

}  // namespace ir
