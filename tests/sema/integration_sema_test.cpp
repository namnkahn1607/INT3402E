#include <gtest/gtest.h>

#include <memory>
#include <variant>

#include "ast/decl.h"
#include "ast/expr.h"
#include "ast/stmt.h"
#include "ast/translation_unit.h"
#include "common/diagnostic.h"
#include "sema_test_helper.h"

namespace {

using sema::test::AnalyzeSource;

const ast::VarDecl& AsVarDecl(const ast::Stmt& stmt) {
    const auto& decl_stmt = dynamic_cast<const ast::DeclStmt&>(stmt);
    return dynamic_cast<const ast::VarDecl&>(*decl_stmt.decl);
}

void ExpectExprAnnotated(const ast::Expr& expr) {
    EXPECT_TRUE(expr.resolved_type.has_value());
    switch (expr.kind) {
        case ast::ExprKind::IntLiteral: {
            const auto& lit = dynamic_cast<const ast::IntLiteralExpr&>(expr);
            EXPECT_EQ(lit.resolved_type, ast::Type::Int);
            EXPECT_TRUE(lit.resolved_value.has_value());
            break;
        }
        case ast::ExprKind::BoolLiteral: {
            EXPECT_EQ(expr.resolved_type, ast::Type::Bool);
            break;
        }
        case ast::ExprKind::DeclRef: {
            const auto& ref = dynamic_cast<const ast::DeclRefExpr&>(expr);
            ASSERT_NE(ref.resolved_decl, nullptr);
            EXPECT_EQ(ref.resolved_type, ref.resolved_decl->type);
            break;
        }
        case ast::ExprKind::Binary: {
            const auto& bin = dynamic_cast<const ast::BinaryExpr&>(expr);
            ASSERT_NE(bin.lhs, nullptr);
            ASSERT_NE(bin.rhs, nullptr);
            ExpectExprAnnotated(*bin.lhs);
            ExpectExprAnnotated(*bin.rhs);
            break;
        }
    }
}

void ExpectDeclAnnotated(const ast::Decl& decl) {
    switch (decl.kind) {
        case ast::DeclKind::Var: {
            const auto& var = dynamic_cast<const ast::VarDecl&>(decl);
            if (var.init != nullptr) {
                ExpectExprAnnotated(*var.init);
                EXPECT_EQ(var.init->resolved_type, var.type);
            }
            break;
        }
    }
}

void ExpectStmtAnnotated(const ast::Stmt& stmt) {
    switch (stmt.kind) {
        case ast::StmtKind::Compound: {
            const auto& block = dynamic_cast<const ast::CompoundStmt&>(stmt);
            for (const auto& child : block.body) {
                ASSERT_NE(child, nullptr);
                ExpectStmtAnnotated(*child);
            }
            break;
        }
        case ast::StmtKind::Decl: {
            const auto& decl_stmt = dynamic_cast<const ast::DeclStmt&>(stmt);
            ASSERT_NE(decl_stmt.decl, nullptr);
            ExpectDeclAnnotated(*decl_stmt.decl);
            break;
        }
        case ast::StmtKind::Assign: {
            const auto& assign = dynamic_cast<const ast::AssignStmt&>(stmt);
            ASSERT_NE(assign.target, nullptr);
            ASSERT_NE(assign.value, nullptr);
            ExpectExprAnnotated(*assign.target);
            ExpectExprAnnotated(*assign.value);
            EXPECT_EQ(assign.target->resolved_type, assign.value->resolved_type);
            break;
        }
        case ast::StmtKind::If: {
            const auto& if_stmt = dynamic_cast<const ast::IfStmt&>(stmt);
            ASSERT_NE(if_stmt.condition, nullptr);
            ASSERT_NE(if_stmt.then_branch, nullptr);
            ExpectExprAnnotated(*if_stmt.condition);
            EXPECT_EQ(if_stmt.condition->resolved_type, ast::Type::Bool);
            ExpectStmtAnnotated(*if_stmt.then_branch);
            if (if_stmt.else_branch != nullptr) {
                ExpectStmtAnnotated(*if_stmt.else_branch);
            }
            break;
        }
        case ast::StmtKind::DoWhile: {
            const auto& do_stmt = dynamic_cast<const ast::DoWhileStmt&>(stmt);
            ASSERT_NE(do_stmt.body, nullptr);
            ASSERT_NE(do_stmt.condition, nullptr);
            ExpectStmtAnnotated(*do_stmt.body);
            ExpectExprAnnotated(*do_stmt.condition);
            EXPECT_EQ(do_stmt.condition->resolved_type, ast::Type::Bool);
            break;
        }
        case ast::StmtKind::For: {
            const auto& for_stmt = dynamic_cast<const ast::ForStmt&>(stmt);
            std::visit(
                [](const auto& init) {
                    ASSERT_NE(init, nullptr);
                    ExpectStmtAnnotated(*init);
                },
                for_stmt.init);
            ASSERT_NE(for_stmt.condition, nullptr);
            ASSERT_NE(for_stmt.step, nullptr);
            ASSERT_NE(for_stmt.body, nullptr);
            ExpectExprAnnotated(*for_stmt.condition);
            EXPECT_EQ(for_stmt.condition->resolved_type, ast::Type::Bool);
            ExpectStmtAnnotated(*for_stmt.step);
            ExpectStmtAnnotated(*for_stmt.body);
            break;
        }
        case ast::StmtKind::Print: {
            const auto& print_stmt = dynamic_cast<const ast::PrintStmt&>(stmt);
            ASSERT_NE(print_stmt.value, nullptr);
            ExpectExprAnnotated(*print_stmt.value);
            break;
        }
    }
}

void ExpectFullyAnnotated(const ast::TranslationUnit& unit) {
    for (const auto& stmt : unit.statements) {
        ASSERT_NE(stmt, nullptr);
        ExpectStmtAnnotated(*stmt);
    }
}

TEST(IntegrationSemaTest, DocumentedEndToEndProgramIsFullyAnnotated) {
    const auto result = AnalyzeSource(
        "int x = 1 + 2 * 3;\n"
        "bool flag = x >= 7 == true;\n"
        "if (flag) {\n"
        "    int x = 10;\n"
        "    print(x);\n"
        "} else {\n"
        "    print(0);\n"
        "}\n"
        "for (int i = 0; 2 > i; i = i + 1) {\n"
        "    do {\n"
        "        x = x + 1;\n"
        "    } while (x == 8);\n"
        "}\n"
        "print(x);\n");

    ASSERT_NE(result.unit, nullptr);
    EXPECT_TRUE(result.diagnostics.empty());
    ExpectFullyAnnotated(*result.unit);

    ASSERT_EQ(result.unit->statements.size(), 5U);
    const auto& outer_x   = AsVarDecl(*result.unit->statements[0]);
    const auto& flag_decl = AsVarDecl(*result.unit->statements[1]);
    const auto& if_stmt   = dynamic_cast<const ast::IfStmt&>(*result.unit->statements[2]);
    const auto& for_stmt  = dynamic_cast<const ast::ForStmt&>(*result.unit->statements[3]);
    const auto& end_print = dynamic_cast<const ast::PrintStmt&>(*result.unit->statements[4]);

    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*if_stmt.condition).resolved_decl, &flag_decl);

    const auto& inner_x     = AsVarDecl(*if_stmt.then_branch->body[0]);
    const auto& inner_print = dynamic_cast<const ast::PrintStmt&>(*if_stmt.then_branch->body[1]);
    EXPECT_NE(&inner_x, &outer_x);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*inner_print.value).resolved_decl, &inner_x);

    const auto& loop_i  = AsVarDecl(*std::get<std::unique_ptr<ast::DeclStmt>>(for_stmt.init));
    const auto& cond_gt = dynamic_cast<const ast::BinaryExpr&>(*for_stmt.condition);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*cond_gt.rhs).resolved_decl, &loop_i);
    EXPECT_EQ(for_stmt.step->target->resolved_decl, &loop_i);
    const auto& step_add = dynamic_cast<const ast::BinaryExpr&>(*for_stmt.step->value);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*step_add.lhs).resolved_decl, &loop_i);

    const auto& do_stmt  = dynamic_cast<const ast::DoWhileStmt&>(*for_stmt.body->body[0]);
    const auto& x_assign = dynamic_cast<const ast::AssignStmt&>(*do_stmt.body->body[0]);
    EXPECT_EQ(x_assign.target->resolved_decl, &outer_x);
    const auto& x_add = dynamic_cast<const ast::BinaryExpr&>(*x_assign.value);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*x_add.lhs).resolved_decl, &outer_x);
    const auto& do_eq = dynamic_cast<const ast::BinaryExpr&>(*do_stmt.condition);
    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*do_eq.lhs).resolved_decl, &outer_x);

    EXPECT_EQ(dynamic_cast<const ast::DeclRefExpr&>(*end_print.value).resolved_decl, &outer_x);
}

TEST(IntegrationSemaTest, CollectsMultipleDistinctSemanticErrorsInSourceOrderWithoutCascading) {
    const auto result = AnalyzeSource(
        "int big = 2147483648;\n"
        "int self = self + 1;\n"
        "bool self = true;\n"
        "int bad = 1 + true;\n"
        "if (big) {\n"
        "}\n"
        "for (int i = 0; 2 > i; i = i + 1) {\n"
        "    int i = 5;\n"
        "}\n"
        "print(missing);\n");

    ASSERT_NE(result.unit, nullptr);
    ASSERT_EQ(result.diagnostics.size(), 7U);

    struct ExpectedDiag {
        int line;
        int col;
    };
    constexpr auto expected = std::to_array<ExpectedDiag>({
        {.line = 1, .col = 11},  // 2147483648
        {.line = 2, .col = 12},  // self in own init
        {.line = 3, .col = 1},   // redeclaration of self
        {.line = 4, .col = 13},  // 1 + true
        {.line = 5, .col = 5},   // non-bool if condition
        {.line = 8, .col = 5},   // redeclaration of loop i
        {.line = 10, .col = 7},  // undeclared missing
    });
    for (std::size_t idx = 0; idx < 7U; ++idx) {
        SCOPED_TRACE(idx);
        EXPECT_EQ(result.diagnostics[idx].severity, common::Severity::kError);
        EXPECT_EQ(result.diagnostics[idx].loc.line, expected[idx].line);
        EXPECT_EQ(result.diagnostics[idx].loc.col, expected[idx].col);
    }

    ASSERT_EQ(result.diagnostics[2].notes.size(), 1U);
    EXPECT_EQ(result.diagnostics[2].notes[0].loc.line, 2);
    EXPECT_EQ(result.diagnostics[2].notes[0].loc.col, 1);

    ASSERT_EQ(result.diagnostics[5].notes.size(), 1U);
    EXPECT_EQ(result.diagnostics[5].notes[0].loc.line, 7);
    EXPECT_EQ(result.diagnostics[5].notes[0].loc.col, 6);
}

TEST(IntegrationSemaTest, NestedControlFlowEmptyBlocksAndUninitializedForInitSucceed) {
    const auto result = AnalyzeSource(
        "bool flag = false;\n"
        "if (flag) {}\n"
        "int acc = 0;\n"
        "for (int k; 5 > acc; acc = acc + 1) {\n"
        "    do {\n"
        "        for (acc = 1; 3 > acc; acc = acc + 1) {\n"
        "            bool acc = true;\n"
        "            if (acc) {\n"
        "                print(acc);\n"
        "            }\n"
        "        }\n"
        "    } while (false);\n"
        "    print(k);\n"
        "}\n"
        "print(acc);\n");

    ASSERT_NE(result.unit, nullptr);
    EXPECT_TRUE(result.diagnostics.empty());
    ExpectFullyAnnotated(*result.unit);
}

}  // namespace
