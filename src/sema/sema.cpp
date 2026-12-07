#include "sema/sema.h"

#include <cassert>
#include <charconv>
#include <cstdint>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

namespace sema {

namespace {

std::string_view TypeName(ast::Type type) {
    switch (type) {
        case ast::Type::Bool: return "bool";
        case ast::Type::Int: return "int";
    }
    assert(false && "unhandled ast::Type");
    return "?";
}

std::string_view BinaryOpSpelling(ast::BinaryOp op) {
    switch (op) {
        case ast::BinaryOp::Add: return "+";
        case ast::BinaryOp::Sub: return "-";
        case ast::BinaryOp::Mul: return "*";
        case ast::BinaryOp::Div: return "/";
        case ast::BinaryOp::Lt: return "<";
        case ast::BinaryOp::Le: return "<=";
        case ast::BinaryOp::Gt: return ">";
        case ast::BinaryOp::Ge: return ">=";
        case ast::BinaryOp::Eq: return "==";
        case ast::BinaryOp::Ne: return "!=";
    }
    assert(false && "unhandled ast::BinaryOp");
    return "?";
}

}  // namespace

SemanticAnalyzer::SemanticAnalyzer(common::DiagnosisEngine& diag) : diag_{diag} {}

void SemanticAnalyzer::Analyze(ast::TranslationUnit& unit) {
    scopes_ = {};
    symbols_.clear();
    ScopeGuard file_scope{scopes_};
    for (const auto& stmt : unit.statements) {
        assert(stmt && "TranslationUnit has null top-level statement");
        CheckStmt(*stmt);
    }
}

void SemanticAnalyzer::CheckStmt(ast::Stmt& stmt) {
    switch (stmt.kind) {
        case ast::StmtKind::Compound:
            CheckCompoundStmt(dynamic_cast<ast::CompoundStmt&>(stmt));
            break;
        case ast::StmtKind::Decl: CheckDeclStmt(dynamic_cast<ast::DeclStmt&>(stmt)); break;
        case ast::StmtKind::Assign: CheckAssignStmt(dynamic_cast<ast::AssignStmt&>(stmt)); break;
        case ast::StmtKind::If: CheckIfStmt(dynamic_cast<ast::IfStmt&>(stmt)); break;
        case ast::StmtKind::DoWhile: CheckDoWhileStmt(dynamic_cast<ast::DoWhileStmt&>(stmt)); break;
        case ast::StmtKind::For: CheckForStmt(dynamic_cast<ast::ForStmt&>(stmt)); break;
        case ast::StmtKind::Print: CheckPrintStmt(dynamic_cast<ast::PrintStmt&>(stmt)); break;
    }
}

void SemanticAnalyzer::CheckCompoundStmt(ast::CompoundStmt& stmt, bool is_control_body) {
    ScopeGuard block_scope{scopes_, is_control_body};
    for (const auto& child : stmt.body) {
        assert(child && "CompoundStmt has null child");
        CheckStmt(*child);
    }
}

void SemanticAnalyzer::CheckDeclStmt(ast::DeclStmt& stmt) {
    assert(stmt.decl && "DeclStmt missing decl");
    switch (stmt.decl->kind) {
        case ast::DeclKind::Var: CheckVarDecl(dynamic_cast<ast::VarDecl&>(*stmt.decl)); break;
    }
}

void SemanticAnalyzer::CheckVarDecl(ast::VarDecl& decl) {
    const bool  has_init = decl.init != nullptr;
    const auto* prev     = scopes_.Declare(decl, /*initializing=*/has_init);
    if (prev != nullptr) {
        decl.symbol_id = 0;
        ReportError(decl.loc, "redeclaration of '" + decl.name + "'",
                    {common::Note{.loc = prev->loc, .message = "previous declaration is here"}});
    } else {
        decl.symbol_id = symbols_.size() + 1;
        symbols_.push_back({.id    = decl.symbol_id,
                            .name  = decl.name,
                            .type  = TypeName(decl.type),
                            .scope = scopes_.CurrentId(),
                            .line  = decl.loc.line});
    }

    if (!has_init) return;

    const auto init_type = CheckExpr(*decl.init);
    if (prev == nullptr) {
        scopes_.MarkInitialized(decl.name);
    }
    if (init_type && *init_type != decl.type) {
        ReportError(decl.init->loc, "cannot initialize variable '" + decl.name + "' of type '" +
                                        std::string{TypeName(decl.type)} +
                                        "' with value of type '" +
                                        std::string{TypeName(*init_type)} + "'");
    }
}

void SemanticAnalyzer::CheckAssignStmt(ast::AssignStmt& stmt) {
    assert(stmt.target && "AssignStmt missing target");
    assert(stmt.value && "AssignStmt missing value");

    // Check both target and value so an undeclared LHS does not hide RHS errors.
    const auto target_type = CheckExpr(*stmt.target);
    const auto value_type  = CheckExpr(*stmt.value);
    if (target_type && value_type && *target_type != *value_type) {
        ReportError(stmt.value->loc, "cannot assign value of type '" +
                                         std::string{TypeName(*value_type)} + "' to variable '" +
                                         stmt.target->name + "' of type '" +
                                         std::string{TypeName(*target_type)} + "'");
    }
}

void SemanticAnalyzer::CheckPrintStmt(ast::PrintStmt& stmt) {
    assert(stmt.value && "PrintStmt missing value");
    (void)CheckExpr(*stmt.value);
}

void SemanticAnalyzer::RequireBoolCondition(ast::Expr& cond, std::string_view context) {
    const auto cond_type = CheckExpr(cond);
    if (cond_type && *cond_type != ast::Type::Bool) {
        ReportError(cond.loc, "condition of '" + std::string{context} +
                                  "' statement must have type 'bool', got '" +
                                  std::string{TypeName(*cond_type)} + "'");
    }
}

void SemanticAnalyzer::CheckIfStmt(ast::IfStmt& stmt) {
    assert(stmt.condition && "IfStmt missing condition");
    assert(stmt.then_branch && "IfStmt missing then_branch");
    RequireBoolCondition(*stmt.condition, "if");
    CheckCompoundStmt(*stmt.then_branch);
    if (stmt.else_branch) {
        CheckCompoundStmt(*stmt.else_branch);
    }
}

void SemanticAnalyzer::CheckDoWhileStmt(ast::DoWhileStmt& stmt) {
    assert(stmt.body && "DoWhileStmt missing body");
    assert(stmt.condition && "DoWhileStmt missing condition");
    // Body scope ends before evaluating the loop condition.
    CheckCompoundStmt(*stmt.body);
    RequireBoolCondition(*stmt.condition, "do-while");
}

void SemanticAnalyzer::CheckForStmt(ast::ForStmt& stmt) {
    assert(stmt.condition && "ForStmt missing condition");
    assert(stmt.step && "ForStmt missing step");
    assert(stmt.body && "ForStmt missing body");

    ScopeGuard for_scope{scopes_};
    std::visit(
        [this](const auto& init) {
            assert(init && "ForStmt missing init");
            CheckStmt(*init);
        },
        stmt.init);
    RequireBoolCondition(*stmt.condition, "for");
    CheckAssignStmt(*stmt.step);
    CheckCompoundStmt(*stmt.body, /*is_control_body=*/true);
}

std::optional<ast::Type> SemanticAnalyzer::CheckExpr(ast::Expr& expr) {
    switch (expr.kind) {
        case ast::ExprKind::IntLiteral:
            return CheckIntLiteral(dynamic_cast<ast::IntLiteralExpr&>(expr));
        case ast::ExprKind::BoolLiteral:
            return CheckBoolLiteral(dynamic_cast<ast::BoolLiteralExpr&>(expr));
        case ast::ExprKind::DeclRef: return CheckDeclRef(dynamic_cast<ast::DeclRefExpr&>(expr));
        case ast::ExprKind::Binary: return CheckBinary(dynamic_cast<ast::BinaryExpr&>(expr));
    }
    assert(false && "unhandled ast::ExprKind");
    return std::nullopt;
}

std::optional<ast::Type> SemanticAnalyzer::CheckIntLiteral(ast::IntLiteralExpr& expr) {
    // Keep `resolved_type` as `int` even on literal errors so enclosing expressions
    // do not report spurious type-mismatch cascades alongside the literal error.
    expr.resolved_type = ast::Type::Int;

    if (expr.spelling.size() > 1 && expr.spelling[0] == '0') {
        expr.resolved_value = std::nullopt;
        ReportError(expr.loc,
                    "leading-zero integer literal '" + expr.spelling + "' is not supported");
        return ast::Type::Int;
    }

    std::int32_t      value = 0;
    const char* const begin = expr.spelling.data();
    const char* const end   = begin + expr.spelling.size();
    const auto [ptr, ec]    = std::from_chars(begin, end, value, 10);
    if (ec != std::errc{} || ptr != end || value < 0) {
        expr.resolved_value = std::nullopt;
        ReportError(expr.loc, "integer literal '" + expr.spelling +
                                  "' is out of 32-bit signed integer range");
        return ast::Type::Int;
    }

    expr.resolved_value = value;
    return ast::Type::Int;
}

std::optional<ast::Type> SemanticAnalyzer::CheckBoolLiteral(ast::BoolLiteralExpr& expr) {
    expr.resolved_type = ast::Type::Bool;
    return ast::Type::Bool;
}

std::optional<ast::Type> SemanticAnalyzer::CheckDeclRef(ast::DeclRefExpr& expr) {
    const auto entry = scopes_.Lookup(expr.name);
    if (!entry) {
        expr.resolved_decl = nullptr;
        expr.resolved_type = std::nullopt;
        ReportError(expr.loc, "use of undeclared identifier '" + expr.name + "'");
        return std::nullopt;
    }
    if (entry->initializing) {
        expr.resolved_decl = nullptr;
        expr.resolved_type = std::nullopt;
        ReportError(expr.loc, "variable '" + expr.name + "' used in its own initializer");
        return std::nullopt;
    }

    expr.resolved_decl = entry->decl;
    expr.resolved_type = entry->decl->type;
    return expr.resolved_type;
}

std::optional<ast::Type> SemanticAnalyzer::CheckBinary(ast::BinaryExpr& expr) {
    assert(expr.lhs && "BinaryExpr missing lhs");
    assert(expr.rhs && "BinaryExpr missing rhs");

    // Check both sides even when one fails so independent operand errors are
    // collected in a single pass.
    const auto lhs_type = CheckExpr(*expr.lhs);
    const auto rhs_type = CheckExpr(*expr.rhs);
    if (!lhs_type || !rhs_type) {
        expr.resolved_type = std::nullopt;
        return std::nullopt;
    }

    const auto mismatch_message = [&]() {
        return "invalid operands to '" + std::string{BinaryOpSpelling(expr.op)} + "' ('" +
               std::string{TypeName(*lhs_type)} + "' and '" + std::string{TypeName(*rhs_type)} +
               "')";
    };

    switch (expr.op) {
        case ast::BinaryOp::Add:
        case ast::BinaryOp::Mul:
            if (*lhs_type != ast::Type::Int || *rhs_type != ast::Type::Int) {
                ReportError(expr.loc, mismatch_message());
                expr.resolved_type = std::nullopt;
                return std::nullopt;
            }
            expr.resolved_type = ast::Type::Int;
            return ast::Type::Int;

        case ast::BinaryOp::Gt:
        case ast::BinaryOp::Ge:
            if (*lhs_type != ast::Type::Int || *rhs_type != ast::Type::Int) {
                ReportError(expr.loc, mismatch_message());
                expr.resolved_type = std::nullopt;
                return std::nullopt;
            }
            expr.resolved_type = ast::Type::Bool;
            return ast::Type::Bool;

        case ast::BinaryOp::Eq:
            if (*lhs_type != *rhs_type) {
                ReportError(expr.loc, mismatch_message());
                expr.resolved_type = std::nullopt;
                return std::nullopt;
            }
            expr.resolved_type = ast::Type::Bool;
            return ast::Type::Bool;

        case ast::BinaryOp::Sub:
        case ast::BinaryOp::Div:
        case ast::BinaryOp::Lt:
        case ast::BinaryOp::Le:
        case ast::BinaryOp::Ne:
            ReportError(expr.loc, "unsupported binary operator '" +
                                      std::string{BinaryOpSpelling(expr.op)} + "'");
            expr.resolved_type = std::nullopt;
            return std::nullopt;
    }

    assert(false && "unhandled ast::BinaryOp");
    return std::nullopt;
}

void SemanticAnalyzer::ReportError(common::Location loc, std::string message,
                                   std::vector<common::Note> notes) {
    diag_.Record({.loc      = loc,
                  .severity = common::Severity::kError,
                  .message  = std::move(message),
                  .notes    = std::move(notes)});
}

}  // namespace sema
