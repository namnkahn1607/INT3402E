#pragma once

#include <gtest/gtest.h>

#include <string>

#include "common/diagnostic.h"
#include "ir/lowering.h"
#include "ir/tac.h"
#include "lexer/lexer.h"
#include "parser/parser.h"
#include "sema/sema.h"

namespace ir::test {

inline ir::Program LowerSource(const std::string& source) {
    common::DiagnosisEngine parse_diag;
    lexer::Lexer            lexer{parse_diag};
    const auto              tokens = lexer.Tokenize(source);

    parser::Parser parser{source, tokens, parse_diag};
    auto           unit = parser.ParseTranslationUnit();

    EXPECT_FALSE(parse_diag.HasErrors());
    EXPECT_NE(unit, nullptr);
    if (unit == nullptr) return {};

    common::DiagnosisEngine sema_diag;
    sema::SemanticAnalyzer  analyzer{sema_diag};
    analyzer.Analyze(*unit);

    EXPECT_FALSE(sema_diag.HasErrors());
    if (sema_diag.HasErrors()) return {};

    return ir::Lower(*unit);
}

}  // namespace ir::test
