#pragma once

#include <optional>
#include <string>
#include <vector>

#include "ast/expr.h"
#include "ast/stmt.h"
#include "ast/translation_unit.h"
#include "common/diagnostic.h"
#include "sema/scope.h"

namespace sema {

class SemanticAnalyzer {
public:
    explicit SemanticAnalyzer(common::DiagnosisEngine& diag);

    void Analyze(ast::TranslationUnit& unit);

    // Returns `std::nullopt` when `expr` or a subexpression fails type checking
    // (error poisoning) so callers can suppress cascading diagnostics.
    std::optional<ast::Type> CheckExpr(ast::Expr& expr);

private:
    void CheckStmt(ast::Stmt& stmt);
    void CheckCompoundStmt(ast::CompoundStmt& stmt, bool is_control_body = false);
    void CheckDeclStmt(ast::DeclStmt& stmt);
    void CheckVarDecl(ast::VarDecl& decl);
    void CheckAssignStmt(ast::AssignStmt& stmt);
    void CheckPrintStmt(ast::PrintStmt& stmt);

    std::optional<ast::Type> CheckIntLiteral(ast::IntLiteralExpr& expr);
    std::optional<ast::Type> CheckBoolLiteral(ast::BoolLiteralExpr& expr);
    std::optional<ast::Type> CheckDeclRef(ast::DeclRefExpr& expr);
    std::optional<ast::Type> CheckBinary(ast::BinaryExpr& expr);

    void ReportError(common::Location loc, std::string message,
                     std::vector<common::Note> notes = {});

    common::DiagnosisEngine& diag_;
    ScopeStack               scopes_;
};

}  // namespace sema
