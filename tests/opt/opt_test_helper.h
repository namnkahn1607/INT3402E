#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>

#include "common/diagnostic.h"
#include "ir/tac.h"
#include "ir/tac_printer.h"
#include "ir/tac_reader.h"

namespace opt::test {

inline ir::Program ParseTac(std::string_view text) {
    common::DiagnosisEngine diag;
    const auto              program = ir::ReadTac(text, diag);
    EXPECT_TRUE(diag.Collected().empty());
    EXPECT_TRUE(program.has_value());
    return program.value_or(ir::Program{});
}

inline std::string FormatTac(const ir::Program& program) {
    std::ostringstream out;
    ir::PrintTac(program, out);
    return out.str();
}

inline std::size_t CountLabels(const ir::Program& program) {
    return static_cast<std::size_t>(std::ranges::count_if(
        program.instructions,
        [](const auto& inst) { return std::holds_alternative<ir::LabelInst>(inst); }));
}

inline std::size_t CountNonLabelInstructions(const ir::Program& program) {
    return program.instructions.size() - CountLabels(program);
}

}  // namespace opt::test
