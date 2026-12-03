#include <gtest/gtest.h>

#include <cstdint>
#include <memory>

#include "ast/expr.h"
#include "common/diagnostic.h"
#include "common/location.h"
#include "sema_test_helper.h"

namespace {

using sema::test::AnalyzeExpression;
using sema::test::AnalyzeSource;

TEST(ExprSemaTest, ValidIntLiteralsResolveTypeAndValue) {
    struct Case {
        const char*  source;
        std::int32_t expected;
    };
    for (const auto& test_case : std::to_array<Case>({
             {.source = "0", .expected = 0},
             {.source = "42", .expected = 42},
             {.source = "2147483647", .expected = 2147483647},
         })) {
        SCOPED_TRACE(test_case.source);
        const auto result = AnalyzeExpression(test_case.source);
        ASSERT_NE(result.expr, nullptr);
        EXPECT_TRUE(result.diagnostics.empty());
        EXPECT_EQ(result.type, ast::Type::Int);
        EXPECT_EQ(result.expr->resolved_type, ast::Type::Int);

        const auto* lit = dynamic_cast<const ast::IntLiteralExpr*>(result.expr.get());
        ASSERT_NE(lit, nullptr);
        EXPECT_EQ(lit->resolved_value, test_case.expected);
    }
}

TEST(ExprSemaTest, OutOfRangeIntLiteralsReportErrorAndLeaveValueUnset) {
    for (const auto* source : {"2147483648", "99999999999999999999"}) {
        SCOPED_TRACE(source);
        const auto result = AnalyzeExpression(source);
        ASSERT_NE(result.expr, nullptr);
        EXPECT_EQ(result.type, ast::Type::Int);
        EXPECT_EQ(result.expr->resolved_type, ast::Type::Int);

        const auto* lit = dynamic_cast<const ast::IntLiteralExpr*>(result.expr.get());
        ASSERT_NE(lit, nullptr);
        EXPECT_EQ(lit->resolved_value, std::nullopt);

        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].severity, common::Severity::kError);
        EXPECT_EQ(result.diagnostics[0].loc.line, 1);
        EXPECT_EQ(result.diagnostics[0].loc.col, 1);
    }
}

TEST(ExprSemaTest, OverflowLiteralKeepsIntTypeToAvoidSpuriousArithmeticCascade) {
    {
        const auto result = AnalyzeExpression("2147483648 + 1");
        ASSERT_NE(result.expr, nullptr);
        EXPECT_EQ(result.type, ast::Type::Int);
        EXPECT_EQ(result.expr->resolved_type, ast::Type::Int);
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.col, 1);
    }
    {
        const auto result = AnalyzeExpression("2147483648 + true");
        ASSERT_NE(result.expr, nullptr);
        EXPECT_EQ(result.type, std::nullopt);
        EXPECT_EQ(result.expr->resolved_type, std::nullopt);
        ASSERT_EQ(result.diagnostics.size(), 2U);
        EXPECT_EQ(result.diagnostics[0].loc.col, 1);
        EXPECT_EQ(result.diagnostics[1].loc.col, 12);
    }
}

TEST(ExprSemaTest, LeadingZeroIntLiteralsReportErrorAndKeepIntType) {
    for (const auto* source : {"00", "07", "08", "010", "00042"}) {
        SCOPED_TRACE(source);
        const auto result = AnalyzeExpression(source);
        ASSERT_NE(result.expr, nullptr);
        EXPECT_EQ(result.type, ast::Type::Int);
        EXPECT_EQ(result.expr->resolved_type, ast::Type::Int);

        const auto* lit = dynamic_cast<const ast::IntLiteralExpr*>(result.expr.get());
        ASSERT_NE(lit, nullptr);
        EXPECT_EQ(lit->resolved_value, std::nullopt);

        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].severity, common::Severity::kError);
        EXPECT_EQ(result.diagnostics[0].loc.line, 1);
        EXPECT_EQ(result.diagnostics[0].loc.col, 1);
    }

    {
        const auto result = AnalyzeExpression("007 + 1");
        ASSERT_NE(result.expr, nullptr);
        EXPECT_EQ(result.type, ast::Type::Int);
        EXPECT_EQ(result.expr->resolved_type, ast::Type::Int);
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.col, 1);
    }
    {
        const auto result = AnalyzeExpression("007 + true");
        ASSERT_NE(result.expr, nullptr);
        EXPECT_EQ(result.type, std::nullopt);
        EXPECT_EQ(result.expr->resolved_type, std::nullopt);
        ASSERT_EQ(result.diagnostics.size(), 2U);
        EXPECT_EQ(result.diagnostics[0].loc.col, 1);
        EXPECT_EQ(result.diagnostics[1].loc.col, 5);
    }
}

TEST(ExprSemaTest, BoolLiteralsResolveType) {
    for (const auto* source : {"true", "false"}) {
        SCOPED_TRACE(source);
        const auto result = AnalyzeExpression(source);
        ASSERT_NE(result.expr, nullptr);
        EXPECT_TRUE(result.diagnostics.empty());
        EXPECT_EQ(result.type, ast::Type::Bool);
        EXPECT_EQ(result.expr->resolved_type, ast::Type::Bool);
    }
}

TEST(ExprSemaTest, UndeclaredIdentifierReportsErrorAndClearsAnnotations) {
    const auto result = AnalyzeExpression("x");
    ASSERT_NE(result.expr, nullptr);
    EXPECT_EQ(result.type, std::nullopt);
    EXPECT_EQ(result.expr->resolved_type, std::nullopt);

    const auto* ref = dynamic_cast<const ast::DeclRefExpr*>(result.expr.get());
    ASSERT_NE(ref, nullptr);
    EXPECT_EQ(ref->resolved_decl, nullptr);

    ASSERT_EQ(result.diagnostics.size(), 1U);
    EXPECT_EQ(result.diagnostics[0].severity, common::Severity::kError);
    EXPECT_EQ(result.diagnostics[0].loc.line, 1);
    EXPECT_EQ(result.diagnostics[0].loc.col, 1);
    EXPECT_EQ(result.diagnostics[0].message, "use of undeclared identifier 'x'");
}

TEST(ExprSemaTest, ValidBinaryExpressionsResolveExpectedTypes) {
    struct Case {
        const char* source;
        ast::Type   expected;
    };
    for (const auto& test_case : std::to_array<Case>({
             {.source = "1 + 2", .expected = ast::Type::Int},
             {.source = "3 * 4", .expected = ast::Type::Int},
             {.source = "5 > 2", .expected = ast::Type::Bool},
             {.source = "5 >= 5", .expected = ast::Type::Bool},
             {.source = "1 == 2", .expected = ast::Type::Bool},
             {.source = "true == false", .expected = ast::Type::Bool},
             {.source = "1 + 2 * 3 >= 7 == true", .expected = ast::Type::Bool},
         })) {
        SCOPED_TRACE(test_case.source);
        const auto result = AnalyzeExpression(test_case.source);
        ASSERT_NE(result.expr, nullptr);
        EXPECT_TRUE(result.diagnostics.empty());
        EXPECT_EQ(result.type, test_case.expected);
        EXPECT_EQ(result.expr->resolved_type, test_case.expected);
    }
}

TEST(ExprSemaTest, InvalidBinaryOperandTypesReportOperatorError) {
    struct Case {
        const char* source;
        int         op_col;
    };
    for (const auto& test_case : std::to_array<Case>({
             {.source = "1 + true", .op_col = 3},
             {.source = "false * 2", .op_col = 7},
             {.source = "true > false", .op_col = 6},
             {.source = "1 >= false", .op_col = 3},
             {.source = "1 == true", .op_col = 3},
             {.source = "false == 0", .op_col = 7},
         })) {
        SCOPED_TRACE(test_case.source);
        const auto result = AnalyzeExpression(test_case.source);
        ASSERT_NE(result.expr, nullptr);
        EXPECT_EQ(result.type, std::nullopt);
        EXPECT_EQ(result.expr->resolved_type, std::nullopt);

        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].severity, common::Severity::kError);
        EXPECT_EQ(result.diagnostics[0].loc.line, 1);
        EXPECT_EQ(result.diagnostics[0].loc.col, test_case.op_col);
    }
}

TEST(ExprSemaTest, UnsupportedBinaryOperatorsReportDiagnostic) {
    for (const auto op : {ast::BinaryOp::Sub, ast::BinaryOp::Div, ast::BinaryOp::Lt,
                          ast::BinaryOp::Le, ast::BinaryOp::Ne}) {
        common::DiagnosisEngine diag;
        sema::SemanticAnalyzer  analyzer{diag};

        const common::Location op_loc{.line = 1, .col = 3};
        auto                   expr = std::make_unique<ast::BinaryExpr>(
            op_loc, op,
            std::make_unique<ast::IntLiteralExpr>(common::Location{.line = 1, .col = 1}, "1"),
            std::make_unique<ast::IntLiteralExpr>(common::Location{.line = 1, .col = 5}, "2"));

        EXPECT_EQ(analyzer.CheckExpr(*expr), std::nullopt);
        EXPECT_EQ(expr->resolved_type, std::nullopt);
        ASSERT_EQ(diag.Collected().size(), 1U);
        EXPECT_EQ(diag.Collected()[0].loc.line, 1);
        EXPECT_EQ(diag.Collected()[0].loc.col, 3);
    }
}

TEST(ExprSemaTest, ErrorPoisoningSuppressesCascadesWhileCheckingBothOperands) {
    {
        const auto result = AnalyzeExpression("x + true");
        ASSERT_NE(result.expr, nullptr);
        EXPECT_EQ(result.type, std::nullopt);
        EXPECT_EQ(result.expr->resolved_type, std::nullopt);
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.col, 1);
    }
    {
        const auto result = AnalyzeExpression("x + y");
        ASSERT_NE(result.expr, nullptr);
        EXPECT_EQ(result.type, std::nullopt);
        EXPECT_EQ(result.expr->resolved_type, std::nullopt);
        ASSERT_EQ(result.diagnostics.size(), 2U);
        EXPECT_EQ(result.diagnostics[0].loc.col, 1);
        EXPECT_EQ(result.diagnostics[1].loc.col, 5);
    }
    {
        const auto result = AnalyzeExpression("(1 + true) == false");
        ASSERT_NE(result.expr, nullptr);
        EXPECT_EQ(result.type, std::nullopt);
        EXPECT_EQ(result.expr->resolved_type, std::nullopt);
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.col, 4);
    }
}

TEST(ExprSemaTest, EmptyTranslationUnitSucceedsWithoutDiagnostics) {
    const auto result = AnalyzeSource("");
    ASSERT_NE(result.unit, nullptr);
    EXPECT_TRUE(result.diagnostics.empty());
}

}  // namespace
