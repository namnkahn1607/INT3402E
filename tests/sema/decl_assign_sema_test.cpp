#include <gtest/gtest.h>

#include "ast/decl.h"
#include "ast/expr.h"
#include "ast/stmt.h"
#include "common/diagnostic.h"
#include "sema_test_helper.h"

namespace {

using sema::test::AnalyzeSource;

const ast::VarDecl& AsVarDecl(const ast::Stmt& stmt) {
    const auto& decl_stmt = dynamic_cast<const ast::DeclStmt&>(stmt);
    return dynamic_cast<const ast::VarDecl&>(*decl_stmt.decl);
}

TEST(DeclAssignSemaTest, ValidDeclsAssignmentsAndPrintsResolveDeclarationsAndTypes) {
    const auto result = AnalyzeSource(
        "int x;\n"
        "bool flag = true;\n"
        "x = 1 + 2;\n"
        "flag = x >= 3;\n"
        "print(x);\n"
        "print(flag);\n");

    ASSERT_NE(result.unit, nullptr);
    EXPECT_TRUE(result.diagnostics.empty());
    ASSERT_EQ(result.unit->statements.size(), 6U);

    const auto& x_decl    = AsVarDecl(*result.unit->statements[0]);
    const auto& flag_decl = AsVarDecl(*result.unit->statements[1]);

    const auto& assign_x = dynamic_cast<const ast::AssignStmt&>(*result.unit->statements[2]);
    EXPECT_EQ(assign_x.target->resolved_decl, &x_decl);
    EXPECT_EQ(assign_x.target->resolved_type, ast::Type::Int);
    EXPECT_EQ(assign_x.value->resolved_type, ast::Type::Int);

    const auto& assign_flag = dynamic_cast<const ast::AssignStmt&>(*result.unit->statements[3]);
    EXPECT_EQ(assign_flag.target->resolved_decl, &flag_decl);
    EXPECT_EQ(assign_flag.target->resolved_type, ast::Type::Bool);
    EXPECT_EQ(assign_flag.value->resolved_type, ast::Type::Bool);
    const auto& cmp = dynamic_cast<const ast::BinaryExpr&>(*assign_flag.value);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*cmp.lhs).resolved_decl, &x_decl);

    const auto& print_x = dynamic_cast<const ast::PrintStmt&>(*result.unit->statements[4]);
    EXPECT_EQ(print_x.value->resolved_type, ast::Type::Int);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*print_x.value).resolved_decl, &x_decl);

    const auto& print_flag = dynamic_cast<const ast::PrintStmt&>(*result.unit->statements[5]);
    EXPECT_EQ(print_flag.value->resolved_type, ast::Type::Bool);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*print_flag.value).resolved_decl, &flag_decl);
}

TEST(DeclAssignSemaTest, RedeclarationReportsNoteAndPreservesFirstBinding) {
    {
        const auto result = AnalyzeSource(
            "int x = 1;\n"
            "bool x = true;\n"
            "print(x + 2);\n");

        ASSERT_NE(result.unit, nullptr);
        ASSERT_EQ(result.diagnostics.size(), 1U);
        const auto& err = result.diagnostics[0];
        EXPECT_EQ(err.severity, common::Severity::kError);
        EXPECT_EQ(err.loc.line, 2);
        EXPECT_EQ(err.loc.col, 1);
        ASSERT_EQ(err.notes.size(), 1U);
        EXPECT_EQ(err.notes[0].loc.line, 1);
        EXPECT_EQ(err.notes[0].loc.col, 1);

        const auto& first_decl = AsVarDecl(*result.unit->statements[0]);
        const auto& print_stmt = dynamic_cast<const ast::PrintStmt&>(*result.unit->statements[2]);
        const auto& add_expr   = dynamic_cast<const ast::BinaryExpr&>(*print_stmt.value);
        EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*add_expr.lhs).resolved_decl, &first_decl);
        EXPECT_EQ(add_expr.resolved_type, ast::Type::Int);
    }
    {
        const auto result = AnalyzeSource(
            "{\n"
            "    int a = 0;\n"
            "    int a = 1;\n"
            "}\n");

        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.line, 3);
        EXPECT_EQ(result.diagnostics[0].loc.col, 5);
        ASSERT_EQ(result.diagnostics[0].notes.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].notes[0].loc.line, 2);
        EXPECT_EQ(result.diagnostics[0].notes[0].loc.col, 5);
    }
}

TEST(DeclAssignSemaTest, RedeclarationStillChecksInitializerErrors) {
    const auto result = AnalyzeSource(
        "int x = 1;\n"
        "int x = y;\n"
        "print(x);\n");

    ASSERT_NE(result.unit, nullptr);
    ASSERT_EQ(result.diagnostics.size(), 2U);
    EXPECT_EQ(result.diagnostics[0].loc.line, 2);
    EXPECT_EQ(result.diagnostics[0].loc.col, 1);
    EXPECT_EQ(result.diagnostics[1].loc.line, 2);
    EXPECT_EQ(result.diagnostics[1].loc.col, 9);

    const auto& first_decl = AsVarDecl(*result.unit->statements[0]);
    const auto& print_stmt = dynamic_cast<const ast::PrintStmt&>(*result.unit->statements[2]);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*print_stmt.value).resolved_decl, &first_decl);
}

TEST(DeclAssignSemaTest, BlockShadowingResolvesInnerAndRestoresOuterBinding) {
    const auto result = AnalyzeSource(
        "int x = 1;\n"
        "{\n"
        "    bool x = true;\n"
        "    print(x);\n"
        "}\n"
        "print(x);\n");

    ASSERT_NE(result.unit, nullptr);
    EXPECT_TRUE(result.diagnostics.empty());

    const auto& outer_decl = AsVarDecl(*result.unit->statements[0]);
    const auto& block      = dynamic_cast<const ast::CompoundStmt&>(*result.unit->statements[1]);
    const auto& inner_decl = AsVarDecl(*block.body[0]);

    const auto& inner_print = dynamic_cast<const ast::PrintStmt&>(*block.body[1]);
    const auto& inner_ref   = dynamic_cast<const ast::DeclRefExpr&>(*inner_print.value);
    EXPECT_EQ(inner_ref.resolved_decl, &inner_decl);
    EXPECT_EQ(inner_ref.resolved_type, ast::Type::Bool);

    const auto& outer_print = dynamic_cast<const ast::PrintStmt&>(*result.unit->statements[2]);
    const auto& outer_ref   = dynamic_cast<const ast::DeclRefExpr&>(*outer_print.value);
    EXPECT_EQ(outer_ref.resolved_decl, &outer_decl);
    EXPECT_EQ(outer_ref.resolved_type, ast::Type::Int);
}

TEST(DeclAssignSemaTest, SelfReferencingInitializerFailsInInitAndSucceedsAfter) {
    {
        const auto result = AnalyzeSource(
            "int x = x + 1;\n"
            "x = 2;\n");

        ASSERT_NE(result.unit, nullptr);
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.line, 1);
        EXPECT_EQ(result.diagnostics[0].loc.col, 9);
        EXPECT_EQ(result.diagnostics[0].message, "variable 'x' used in its own initializer");

        const auto& x_decl = AsVarDecl(*result.unit->statements[0]);
        const auto& add    = dynamic_cast<const ast::BinaryExpr&>(*x_decl.init);
        const auto& bad    = dynamic_cast<const ast::DeclRefExpr&>(*add.lhs);
        EXPECT_EQ(bad.resolved_decl, nullptr);
        EXPECT_EQ(bad.resolved_type, std::nullopt);

        const auto& assign = dynamic_cast<const ast::AssignStmt&>(*result.unit->statements[1]);
        EXPECT_EQ(assign.target->resolved_decl, &x_decl);
        EXPECT_EQ(assign.target->resolved_type, ast::Type::Int);
    }
    {
        const auto result = AnalyzeSource(
            "int x = 1;\n"
            "{\n"
            "    int x = x + 1;\n"
            "    x = 2;\n"
            "}\n");

        ASSERT_NE(result.unit, nullptr);
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.line, 3);
        EXPECT_EQ(result.diagnostics[0].loc.col, 13);
        EXPECT_EQ(result.diagnostics[0].message, "variable 'x' used in its own initializer");

        const auto& block      = dynamic_cast<const ast::CompoundStmt&>(*result.unit->statements[1]);
        const auto& inner_decl = AsVarDecl(*block.body[0]);
        const auto& add        = dynamic_cast<const ast::BinaryExpr&>(*inner_decl.init);
        EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*add.lhs).resolved_decl, nullptr);

        const auto& assign = dynamic_cast<const ast::AssignStmt&>(*block.body[1]);
        EXPECT_EQ(assign.target->resolved_decl, &inner_decl);
    }
}

TEST(DeclAssignSemaTest, InitializerTypeMismatchesAreReported) {
    {
        const auto result = AnalyzeSource("int x = true;\n");
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.line, 1);
        EXPECT_EQ(result.diagnostics[0].loc.col, 9);
    }
    {
        const auto result = AnalyzeSource("bool b = 1;\n");
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.line, 1);
        EXPECT_EQ(result.diagnostics[0].loc.col, 10);
    }
    {
        const auto result = AnalyzeSource("bool b = 2147483648;\n");
        ASSERT_EQ(result.diagnostics.size(), 2U);
        EXPECT_EQ(result.diagnostics[0].loc.col, 10);
        EXPECT_EQ(result.diagnostics[1].loc.col, 10);
    }
}

TEST(DeclAssignSemaTest, AssignmentTypeMismatchesAndUndeclaredOperandsAreReported) {
    {
        const auto result = AnalyzeSource(
            "int x = 0;\n"
            "x = false;\n");
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.line, 2);
        EXPECT_EQ(result.diagnostics[0].loc.col, 5);
    }
    {
        const auto result = AnalyzeSource(
            "bool b = false;\n"
            "b = 1 + 2;\n");
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.line, 2);
        EXPECT_EQ(result.diagnostics[0].loc.col, 7);
    }
    {
        const auto result = AnalyzeSource("y = 1;\n");
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.line, 1);
        EXPECT_EQ(result.diagnostics[0].loc.col, 1);
    }
    {
        const auto result = AnalyzeSource("y = z;\n");
        ASSERT_EQ(result.diagnostics.size(), 2U);
        EXPECT_EQ(result.diagnostics[0].loc.col, 1);
        EXPECT_EQ(result.diagnostics[1].loc.col, 5);
    }
}

TEST(DeclAssignSemaTest, PrintChecksArgumentExpression) {
    {
        const auto result = AnalyzeSource("print(undeclared);\n");
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.line, 1);
        EXPECT_EQ(result.diagnostics[0].loc.col, 7);
    }
    {
        const auto result = AnalyzeSource("print(1 + true);\n");
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.line, 1);
        EXPECT_EQ(result.diagnostics[0].loc.col, 9);
    }
}

}  // namespace
