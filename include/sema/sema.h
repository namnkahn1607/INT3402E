#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "ast/expr.h"
#include "ast/stmt.h"
#include "ast/translation_unit.h"
#include "common/diagnostic.h"
#include "sema/scope.h"

namespace sema {

struct Symbol {
    std::size_t      id;
    std::string      name;
    std::string_view type;
    std::size_t      scope;
    int              line;
};

class SemanticAnalyzer {
public:
    explicit SemanticAnalyzer(common::DiagnosisEngine& diag);

    void Analyze(ast::TranslationUnit& unit);
    [[nodiscard]] std::span<const Symbol> Symbols() const noexcept { return symbols_; }

    // Returns `std::nullopt` when `expr` or a subexpression fails type checking
    // (error poisoning) so callers can suppress cascading diagnostics.
    std::optional<ast::Type> CheckExpr(ast::Expr& expr);

private:
    void CheckStmt(ast::Stmt& stmt);
    void CheckCompoundStmt(ast::CompoundStmt& stmt, bool is_control_body = false);
    void CheckDeclStmt(ast::DeclStmt& stmt);
    void CheckVarDecl(ast::VarDecl& decl);
    void CheckAssignStmt(ast::AssignStmt& stmt);
    void CheckIfStmt(ast::IfStmt& stmt);
    void CheckDoWhileStmt(ast::DoWhileStmt& stmt);
    void CheckForStmt(ast::ForStmt& stmt);
    void CheckPrintStmt(ast::PrintStmt& stmt);
    void RequireBoolCondition(ast::Expr& cond, std::string_view context);

    std::optional<ast::Type> CheckIntLiteral(ast::IntLiteralExpr& expr);
    std::optional<ast::Type> CheckBoolLiteral(ast::BoolLiteralExpr& expr);
    std::optional<ast::Type> CheckDeclRef(ast::DeclRefExpr& expr);
    std::optional<ast::Type> CheckBinary(ast::BinaryExpr& expr);

    void ReportError(common::Location loc, std::string message,
                     std::vector<common::Note> notes = {});

    common::DiagnosisEngine& diag_;
    ScopeStack               scopes_;
    std::vector<Symbol>      symbols_;
};

}  // namespace sema
