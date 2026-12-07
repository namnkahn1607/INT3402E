#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "ast/decl.h"

namespace sema {

struct SymbolEntry {
    const ast::VarDecl* decl;
    bool                initializing = false;
};

class ScopeStack {
public:
    void PushScope(bool is_control_body = false);
    void PopScope();
    [[nodiscard]] std::size_t CurrentId() const;

    // Returns the conflicting declaration on redeclaration without overwriting
    // the existing binding; returns `nullptr` on success.
    [[nodiscard]] const ast::VarDecl* Declare(const ast::VarDecl& decl, bool initializing = false);

    void MarkInitialized(std::string_view name);

    [[nodiscard]] std::optional<SymbolEntry> Lookup(std::string_view name) const;

private:
    struct Scope {
        std::unordered_map<std::string, SymbolEntry> bindings;
        std::size_t                                  id;
        bool                                         is_control_body = false;
    };

    std::vector<Scope> scopes_;
    std::size_t        next_scope_id_ = 0;
};

class ScopeGuard {
public:
    explicit ScopeGuard(ScopeStack& stack, bool is_control_body = false) : stack_{stack} {
        stack_.PushScope(is_control_body);
    }

    ~ScopeGuard() { stack_.PopScope(); }

    ScopeGuard(const ScopeGuard&)            = delete;
    ScopeGuard& operator=(const ScopeGuard&) = delete;
    ScopeGuard(ScopeGuard&&)                 = delete;
    ScopeGuard& operator=(ScopeGuard&&)      = delete;

private:
    ScopeStack& stack_;
};

}  // namespace sema
