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

TEST(ControlFlowSemaTest, ValidControlFlowStatementsSucceedWithoutDiagnostics) {
    const auto result = AnalyzeSource(
        "int x = 0;\n"
        "if (x == 0) {\n"
        "    x = 1;\n"
        "} else {\n"
        "    x = 2;\n"
        "}\n"
        "do {\n"
        "    x = x + 1;\n"
        "} while (10 > x);\n"
        "for (int i = 0; 3 > i; i = i + 1) {\n"
        "    print(i);\n"
        "}\n");

    ASSERT_NE(result.unit, nullptr);
    EXPECT_TRUE(result.diagnostics.empty());
}

TEST(ControlFlowSemaTest, NonBoolAndPoisonedConditionsBehaveAsExpected) {
    for (const auto& [source, expected_col] : std::to_array<std::pair<const char*, int>>({
             {"if (1) {}\n", 5},
             {"do {} while (42);\n", 14},
             {"for (int i = 0; i; i = i + 1) {}\n", 17},
         })) {
        SCOPED_TRACE(source);
        const auto result = AnalyzeSource(source);
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].severity, common::Severity::kError);
        EXPECT_EQ(result.diagnostics[0].loc.line, 1);
        EXPECT_EQ(result.diagnostics[0].loc.col, expected_col);
    }

    // Poisoned condition expression must not trigger a secondary bool-mismatch error.
    {
        const auto result = AnalyzeSource("if (undeclared) {}\n");
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.col, 5);
        EXPECT_EQ(result.diagnostics[0].message, "use of undeclared identifier 'undeclared'");
    }
}

TEST(ControlFlowSemaTest, IfBranchesHaveIndependentScopesThatDoNotLeak) {
    {
        const auto result = AnalyzeSource(
            "if (true) {\n"
            "    int a = 1;\n"
            "} else {\n"
            "    bool a = false;\n"
            "    print(a);\n"
            "}\n");
        EXPECT_TRUE(result.diagnostics.empty());
    }
    {
        const auto result = AnalyzeSource(
            "if (true) {\n"
            "    int a = 1;\n"
            "}\n"
            "print(a);\n");
        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.line, 4);
        EXPECT_EQ(result.diagnostics[0].loc.col, 7);
    }
}

TEST(ControlFlowSemaTest, DoWhileBodyScopeEndsBeforeCondition) {
    const auto result = AnalyzeSource(
        "do {\n"
        "    int x = 1;\n"
        "} while (x == 1);\n");

    ASSERT_EQ(result.diagnostics.size(), 1U);
    EXPECT_EQ(result.diagnostics[0].loc.line, 3);
    EXPECT_EQ(result.diagnostics[0].loc.col, 10);
    EXPECT_EQ(result.diagnostics[0].message, "use of undeclared identifier 'x'");
}

TEST(ControlFlowSemaTest, ForInitVariableIsVisibleAcrossHeaderAndBodyOnly) {
    {
        const auto result = AnalyzeSource(
            "for (int i = 0; 10 > i; i = i + 1) {\n"
            "    print(i);\n"
            "}\n");

        ASSERT_NE(result.unit, nullptr);
        EXPECT_TRUE(result.diagnostics.empty());

        const auto& for_stmt  = dynamic_cast<const ast::ForStmt&>(*result.unit->statements[0]);
        const auto& init_decl = AsVarDecl(*std::get<std::unique_ptr<ast::DeclStmt>>(for_stmt.init));
        const auto& cond_cmp  = dynamic_cast<const ast::BinaryExpr&>(*for_stmt.condition);
        EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*cond_cmp.rhs).resolved_decl, &init_decl);
        EXPECT_EQ(for_stmt.step->target->resolved_decl, &init_decl);
        const auto& step_add = dynamic_cast<const ast::BinaryExpr&>(*for_stmt.step->value);
        EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*step_add.lhs).resolved_decl, &init_decl);
        const auto& body_print = dynamic_cast<const ast::PrintStmt&>(*for_stmt.body->body[0]);
        EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*body_print.value).resolved_decl,
                  &init_decl);
    }
    {
        const auto result = AnalyzeSource(
            "for (int i = 0; 10 > i; i = i + 1) {}\n"
            "print(i);\n");

        ASSERT_EQ(result.diagnostics.size(), 1U);
        EXPECT_EQ(result.diagnostics[0].loc.line, 2);
        EXPECT_EQ(result.diagnostics[0].loc.col, 7);
    }
}

TEST(ControlFlowSemaTest, RedeclaringForInitVariableInBodyOuterBlockIsError) {
    const auto result = AnalyzeSource(
        "for (int i = 0; 10 > i; i = i + 1) {\n"
        "    int i = 5;\n"
        "}\n");

    ASSERT_EQ(result.diagnostics.size(), 1U);
    EXPECT_EQ(result.diagnostics[0].loc.line, 2);
    EXPECT_EQ(result.diagnostics[0].loc.col, 5);
    EXPECT_EQ(result.diagnostics[0].message, "redeclaration of 'i'");
    ASSERT_EQ(result.diagnostics[0].notes.size(), 1U);
    EXPECT_EQ(result.diagnostics[0].notes[0].loc.line, 1);
    EXPECT_EQ(result.diagnostics[0].notes[0].loc.col, 6);
}

TEST(ControlFlowSemaTest, ShadowingForInitInNestedBlockInsideBodyIsValid) {
    const auto result = AnalyzeSource(
        "for (int i = 0; 10 > i; i = i + 1) {\n"
        "    {\n"
        "        bool i = true;\n"
        "        print(i);\n"
        "    }\n"
        "    print(i);\n"
        "}\n");

    ASSERT_NE(result.unit, nullptr);
    EXPECT_TRUE(result.diagnostics.empty());

    const auto& for_stmt     = dynamic_cast<const ast::ForStmt&>(*result.unit->statements[0]);
    const auto& init_decl    = AsVarDecl(*std::get<std::unique_ptr<ast::DeclStmt>>(for_stmt.init));
    const auto& nested_block = dynamic_cast<const ast::CompoundStmt&>(*for_stmt.body->body[0]);
    const auto& nested_decl  = AsVarDecl(*nested_block.body[0]);

    const auto& inner_print = dynamic_cast<const ast::PrintStmt&>(*nested_block.body[1]);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*inner_print.value).resolved_decl,
              &nested_decl);
    EXPECT_EQ(inner_print.value->resolved_type, ast::Type::Bool);

    const auto& outer_print = dynamic_cast<const ast::PrintStmt&>(*for_stmt.body->body[1]);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*outer_print.value).resolved_decl, &init_decl);
    EXPECT_EQ(outer_print.value->resolved_type, ast::Type::Int);
}

TEST(ControlFlowSemaTest, ForWithAssignInitAllowsShadowingOuterVarInBody) {
    const auto result = AnalyzeSource(
        "int i = 0;\n"
        "for (i = 0; 10 > i; i = i + 1) {\n"
        "    bool i = true;\n"
        "    print(i);\n"
        "}\n"
        "print(i);\n");

    ASSERT_NE(result.unit, nullptr);
    EXPECT_TRUE(result.diagnostics.empty());

    const auto& outer_i    = AsVarDecl(*result.unit->statements[0]);
    const auto& for_stmt   = dynamic_cast<const ast::ForStmt&>(*result.unit->statements[1]);
    const auto& body_i     = AsVarDecl(*for_stmt.body->body[0]);
    const auto& body_print = dynamic_cast<const ast::PrintStmt&>(*for_stmt.body->body[1]);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*body_print.value).resolved_decl, &body_i);

    const auto& after_print = dynamic_cast<const ast::PrintStmt&>(*result.unit->statements[2]);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*after_print.value).resolved_decl, &outer_i);
}

TEST(ControlFlowSemaTest, SelfReferencingForInitDiagnosesInitAndBindsCondAndStep) {
    const auto result = AnalyzeSource(
        "int i = 0;\n"
        "for (int i = i; 10 > i; i = i + 1) {}\n");

    ASSERT_NE(result.unit, nullptr);
    ASSERT_EQ(result.diagnostics.size(), 1U);
    EXPECT_EQ(result.diagnostics[0].loc.line, 2);
    EXPECT_EQ(result.diagnostics[0].loc.col, 14);
    EXPECT_EQ(result.diagnostics[0].message, "variable 'i' used in its own initializer");

    const auto& for_stmt = dynamic_cast<const ast::ForStmt&>(*result.unit->statements[1]);
    const auto& for_decl = AsVarDecl(*std::get<std::unique_ptr<ast::DeclStmt>>(for_stmt.init));
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*for_decl.init).resolved_decl, nullptr);

    const auto& cond_cmp = dynamic_cast<const ast::BinaryExpr&>(*for_stmt.condition);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*cond_cmp.rhs).resolved_decl, &for_decl);
    EXPECT_EQ(for_stmt.step->target->resolved_decl, &for_decl);
}

TEST(ControlFlowSemaTest, ForBodyVariableIsNotVisibleInStep) {
    const auto result = AnalyzeSource(
        "for (int i = 0; 10 > i; j = j + 1) {\n"
        "    int j = 0;\n"
        "}\n");

    ASSERT_EQ(result.diagnostics.size(), 2U);
    EXPECT_EQ(result.diagnostics[0].loc.line, 1);
    EXPECT_EQ(result.diagnostics[0].loc.col, 25);
    EXPECT_EQ(result.diagnostics[1].loc.line, 1);
    EXPECT_EQ(result.diagnostics[1].loc.col, 29);
}

}  // namespace
