#include "ir/lowering.h"

#include <concepts>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <unordered_map>
#include <utility>
#include <variant>

#include "ast/decl.h"
#include "ast/expr.h"
#include "ast/stmt.h"

namespace ir {
namespace {

// Internal compiler error.
[[noreturn]] void Ice(const char* message) {
    std::cerr << "ICE: " << message << '\n';
    std::abort();
}

void Require(bool condition, const char* message) {
    if (!condition) Ice(message);
}

BinOp LowerBinOp(ast::BinaryOp op) {
    switch (op) {
        case ast::BinaryOp::Add: return BinOp::Add;
        case ast::BinaryOp::Mul: return BinOp::Mul;
        case ast::BinaryOp::Gt: return BinOp::Gt;
        case ast::BinaryOp::Ge: return BinOp::Ge;
        case ast::BinaryOp::Eq: return BinOp::Eq;
        case ast::BinaryOp::Sub:
        case ast::BinaryOp::Div:
        case ast::BinaryOp::Lt:
        case ast::BinaryOp::Le:
        case ast::BinaryOp::Ne: Ice("unsupported ast::BinaryOp in IR lowering");
    }
    Ice("unhandled ast::BinaryOp in IR lowering");
}

class Lowerer {
public:
    Program LowerUnit(const ast::TranslationUnit& unit) {
        for (const auto& stmt : unit.statements) {
            Require(stmt != nullptr, "TranslationUnit has null top-level statement");
            LowerStmt(*stmt);
        }
        return std::move(program_);
    }

private:
    template <typename Inst, typename... Args>
        requires std::constructible_from<Instruction, std::in_place_type_t<Inst>, Args...>
    void Emit(Args&&... args) {
        program_.instructions.emplace_back(std::in_place_type<Inst>, std::forward<Args>(args)...);
    }

    std::uint32_t NextVarId() {
        Require(next_var_id_ < std::numeric_limits<std::uint32_t>::max(),
                "TAC variable counter overflow");
        return next_var_id_++;
    }

    Var RegisterVar(const ast::VarDecl& decl) {
        const auto id            = NextVarId();
        const auto [_, inserted] = vars_.emplace(&decl, id);
        Require(inserted, "VarDecl lowered more than once");
        return Var{.name = decl.name, .id = id};
    }

    Temp NextTemp() {
        Require(next_temp_id_ < std::numeric_limits<std::uint32_t>::max(),
                "TAC temp counter overflow");
        return Temp{next_temp_id_++};
    }

    Label NextLabel() {
        Require(next_label_id_ < std::numeric_limits<std::uint32_t>::max(),
                "TAC label counter overflow");
        return Label{next_label_id_++};
    }

    Var LookupVar(const ast::VarDecl* decl) const {
        Require(decl != nullptr, "DeclRefExpr missing sema resolved_decl");
        const auto it = vars_.find(decl);
        Require(it != vars_.end(), "DeclRefExpr references unregistered VarDecl");
        return Var{.name = decl->name, .id = it->second};
    }

    Operand LowerExpr(const ast::Expr& expr) {
        Require(expr.resolved_type.has_value(), "Expr missing sema resolved_type");
        switch (expr.kind) {
            case ast::ExprKind::IntLiteral: {
                const auto& lit = dynamic_cast<const ast::IntLiteralExpr&>(expr);
                Require(lit.resolved_value.has_value(),
                        "IntLiteralExpr missing sema resolved_value");
                return Int{*lit.resolved_value};
            }
            case ast::ExprKind::BoolLiteral: {
                const auto& lit = dynamic_cast<const ast::BoolLiteralExpr&>(expr);
                return Int{lit.value ? 1 : 0};
            }
            case ast::ExprKind::DeclRef: {
                const auto& ref = dynamic_cast<const ast::DeclRefExpr&>(expr);
                return LookupVar(ref.resolved_decl);
            }
            case ast::ExprKind::Binary: {
                const auto& bin = dynamic_cast<const ast::BinaryExpr&>(expr);
                Require(bin.lhs != nullptr && bin.rhs != nullptr, "BinaryExpr missing operand");
                auto       lhs = LowerExpr(*bin.lhs);
                auto       rhs = LowerExpr(*bin.rhs);
                const Temp dst = NextTemp();
                Emit<BinOpInst>(dst, LowerBinOp(bin.op), std::move(lhs), std::move(rhs));
                return dst;
            }
        }
        Ice("unhandled ast::ExprKind in IR lowering");
    }

    void LowerStmt(const ast::Stmt& stmt) {
        switch (stmt.kind) {
            case ast::StmtKind::Compound:
                LowerCompoundStmt(dynamic_cast<const ast::CompoundStmt&>(stmt));
                return;
            case ast::StmtKind::Decl:
                LowerDeclStmt(dynamic_cast<const ast::DeclStmt&>(stmt));
                return;
            case ast::StmtKind::Assign:
                LowerAssignStmt(dynamic_cast<const ast::AssignStmt&>(stmt));
                return;
            case ast::StmtKind::If: LowerIfStmt(dynamic_cast<const ast::IfStmt&>(stmt)); return;
            case ast::StmtKind::DoWhile:
                LowerDoWhileStmt(dynamic_cast<const ast::DoWhileStmt&>(stmt));
                return;
            case ast::StmtKind::For: LowerForStmt(dynamic_cast<const ast::ForStmt&>(stmt)); return;
            case ast::StmtKind::Print:
                LowerPrintStmt(dynamic_cast<const ast::PrintStmt&>(stmt));
                return;
        }
        Ice("unhandled ast::StmtKind in IR lowering");
    }

    void LowerCompoundStmt(const ast::CompoundStmt& stmt) {
        for (const auto& child : stmt.body) {
            Require(child != nullptr, "CompoundStmt has null child");
            LowerStmt(*child);
        }
    }

    void LowerDeclStmt(const ast::DeclStmt& stmt) {
        Require(stmt.decl != nullptr, "DeclStmt missing decl");
        switch (stmt.decl->kind) {
            case ast::DeclKind::Var:
                LowerVarDecl(dynamic_cast<const ast::VarDecl&>(*stmt.decl));
                return;
        }
        Ice("unhandled ast::DeclKind in IR lowering");
    }

    void LowerVarDecl(const ast::VarDecl& decl) {
        if (decl.init == nullptr) {
            Emit<CopyInst>(RegisterVar(decl), Int{0});
            return;
        }
        // Lower the initializer before registering `decl` so any unrejected
        // self-reference triggers `LookupVar`'s unregistered-declaration ICE.
        auto value = LowerExpr(*decl.init);
        Emit<CopyInst>(RegisterVar(decl), std::move(value));
    }

    void LowerAssignStmt(const ast::AssignStmt& stmt) {
        Require(stmt.target != nullptr, "AssignStmt missing target");
        Require(stmt.value != nullptr, "AssignStmt missing value");
        Require(stmt.target->resolved_type.has_value(),
                "AssignStmt target missing sema resolved_type");
        auto value = LowerExpr(*stmt.value);
        Emit<CopyInst>(LookupVar(stmt.target->resolved_decl), std::move(value));
    }

    void LowerIfStmt(const ast::IfStmt& stmt) {
        Require(stmt.condition != nullptr, "IfStmt missing condition");
        Require(stmt.then_branch != nullptr, "IfStmt missing then_branch");

        auto cond = LowerExpr(*stmt.condition);
        if (!stmt.else_branch) {
            const Label end_label = NextLabel();
            Emit<CondGotoInst>(BranchCond::IfFalse, std::move(cond), end_label);
            LowerCompoundStmt(*stmt.then_branch);
            Emit<LabelInst>(end_label);
            return;
        }

        // Allocate both outer labels before lowering branches so nested
        // control flow receives inner label IDs.
        const Label else_label = NextLabel();
        const Label end_label  = NextLabel();
        Emit<CondGotoInst>(BranchCond::IfFalse, std::move(cond), else_label);
        LowerCompoundStmt(*stmt.then_branch);
        Emit<GotoInst>(end_label);
        Emit<LabelInst>(else_label);
        LowerCompoundStmt(*stmt.else_branch);
        Emit<LabelInst>(end_label);
    }

    void LowerDoWhileStmt(const ast::DoWhileStmt& stmt) {
        Require(stmt.body != nullptr, "DoWhileStmt missing body");
        Require(stmt.condition != nullptr, "DoWhileStmt missing condition");

        const Label body_label = NextLabel();
        Emit<LabelInst>(body_label);
        LowerCompoundStmt(*stmt.body);
        auto cond = LowerExpr(*stmt.condition);
        Emit<CondGotoInst>(BranchCond::IfTrue, std::move(cond), body_label);
    }

    void LowerForStmt(const ast::ForStmt& stmt) {
        Require(stmt.condition != nullptr, "ForStmt missing condition");
        Require(stmt.step != nullptr, "ForStmt missing step");
        Require(stmt.body != nullptr, "ForStmt missing body");

        std::visit(
            [this](const auto& init) {
                Require(init != nullptr, "ForStmt missing init");
                LowerStmt(*init);
            },
            stmt.init);

        const Label cond_label = NextLabel();
        const Label end_label  = NextLabel();
        Emit<LabelInst>(cond_label);
        auto cond = LowerExpr(*stmt.condition);
        Emit<CondGotoInst>(BranchCond::IfFalse, std::move(cond), end_label);
        LowerCompoundStmt(*stmt.body);
        LowerAssignStmt(*stmt.step);
        Emit<GotoInst>(cond_label);
        Emit<LabelInst>(end_label);
    }

    void LowerPrintStmt(const ast::PrintStmt& stmt) {
        Require(stmt.value != nullptr, "PrintStmt missing value");
        Emit<PrintInst>(LowerExpr(*stmt.value));
    }

    Program                                                program_;
    std::uint32_t                                          next_var_id_   = 1;
    std::uint32_t                                          next_temp_id_  = 0;
    std::uint32_t                                          next_label_id_ = 0;
    std::unordered_map<const ast::VarDecl*, std::uint32_t> vars_;
};

}  // namespace

Program Lower(const ast::TranslationUnit& unit) {
    Lowerer lowerer;
    return lowerer.LowerUnit(unit);
}

}  // namespace ir
