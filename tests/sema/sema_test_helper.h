#pragma once

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ast/expr.h"
#include "ast/translation_unit.h"
#include "common/diagnostic.h"
#include "lexer/lexer.h"
#include "parser/cursor.h"
#include "parser/expr_parser.h"
#include "parser/parser.h"
#include "sema/sema.h"

namespace sema::test {

struct ExprSemaResult {
    ast::ExprPtr                    expr;
    std::optional<ast::Type>        type;
    std::vector<common::Diagnostic> diagnostics;
};

inline ExprSemaResult AnalyzeExpression(const std::string& expr_source) {
    common::DiagnosisEngine parse_diag;
    lexer::Lexer            lexer{parse_diag};
    const auto              tokens = lexer.Tokenize(expr_source);

    parser::Cursor     cursor{expr_source, tokens, parse_diag};
    parser::ExprParser expr_parser{cursor};
    auto               expr = expr_parser.ParseExpression();

    EXPECT_FALSE(parse_diag.HasErrors());
    EXPECT_TRUE(cursor.AtEnd());
    EXPECT_NE(expr, nullptr);

    common::DiagnosisEngine  sema_diag;
    std::optional<ast::Type> resolved;
    if (expr != nullptr) {
        sema::SemanticAnalyzer analyzer{sema_diag};
        resolved = analyzer.CheckExpr(*expr);
    }

    const auto collected = sema_diag.Collected();
    return ExprSemaResult{
        .expr        = std::move(expr),
        .type        = resolved,
        .diagnostics = std::vector<common::Diagnostic>(collected.begin(), collected.end()),
    };
}

struct SemaResult {
    std::unique_ptr<ast::TranslationUnit> unit;
    std::vector<common::Diagnostic>       diagnostics;
};

inline SemaResult AnalyzeSource(const std::string& source) {
    common::DiagnosisEngine parse_diag;
    lexer::Lexer            lexer{parse_diag};
    const auto              tokens = lexer.Tokenize(source);

    parser::Parser parser{source, tokens, parse_diag};
    auto           unit = parser.ParseTranslationUnit();

    EXPECT_FALSE(parse_diag.HasErrors());
    EXPECT_NE(unit, nullptr);

    common::DiagnosisEngine sema_diag;
    if (unit != nullptr) {
        sema::SemanticAnalyzer analyzer{sema_diag};
        analyzer.Analyze(*unit);
    }

    const auto collected = sema_diag.Collected();
    return SemaResult{
        .unit        = std::move(unit),
        .diagnostics = std::vector<common::Diagnostic>(collected.begin(), collected.end()),
    };
}

}  // namespace sema::test
