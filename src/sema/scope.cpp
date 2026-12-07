#include "sema/scope.h"

#include <cassert>
#include <ranges>

namespace sema {

void ScopeStack::PushScope(bool is_control_body) {
    scopes_.push_back(
        Scope{.bindings = {}, .id = next_scope_id_++, .is_control_body = is_control_body});
}

void ScopeStack::PopScope() {
    assert(!scopes_.empty() && "cannot pop from an empty scope stack");
    scopes_.pop_back();
}

std::size_t ScopeStack::CurrentId() const {
    assert(!scopes_.empty() && "cannot get the ID of an empty scope stack");
    return scopes_.back().id;
}

const ast::VarDecl* ScopeStack::Declare(const ast::VarDecl& decl, bool initializing) {
    assert(!scopes_.empty() && "cannot declare outside of a scope");

    auto& current = scopes_.back();
    if (const auto it = current.bindings.find(decl.name); it != current.bindings.end()) {
        return it->second.decl;
    }

    // Control-loop bodies share redeclaration checking with the loop header scope
    // (`for (int i = 0; ...) { int i = 1; }`) while still acting as a separate block scope.
    if (current.is_control_body && scopes_.size() >= 2) {
        const auto& parent = scopes_[scopes_.size() - 2];
        if (const auto it = parent.bindings.find(decl.name); it != parent.bindings.end()) {
            return it->second.decl;
        }
    }

    current.bindings.emplace(decl.name, SymbolEntry{.decl = &decl, .initializing = initializing});
    return nullptr;
}

void ScopeStack::MarkInitialized(std::string_view name) {
    assert(!scopes_.empty() && "cannot mark initialized outside of a scope");
    auto&      bindings = scopes_.back().bindings;
    const auto it       = bindings.find(std::string{name});
    assert(it != bindings.end() && "symbol not found in current scope");
    it->second.initializing = false;
}

std::optional<SymbolEntry> ScopeStack::Lookup(std::string_view name) const {
    const std::string key{name};
    for (const auto& scope : std::views::reverse(scopes_)) {
        if (const auto found = scope.bindings.find(key); found != scope.bindings.end()) {
            return found->second;
        }
    }
    return std::nullopt;
}

}  // namespace sema
