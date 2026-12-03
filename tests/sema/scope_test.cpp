#include "sema/scope.h"

#include <gtest/gtest.h>

#include "ast/decl.h"
#include "common/location.h"

namespace {

ast::VarDecl MakeVarDecl(int line, int col, ast::Type type, const char* name) {
    return ast::VarDecl{common::Location{.line = line, .col = col}, type, name};
}

TEST(ScopeStackTest, EmptyStackAndUndeclaredLookupReturnNullopt) {
    sema::ScopeStack scopes;
    EXPECT_EQ(scopes.Lookup("x"), std::nullopt);

    scopes.PushScope();
    EXPECT_EQ(scopes.Lookup("x"), std::nullopt);
    scopes.PopScope();
}

TEST(ScopeStackTest, SingleScopeDeclareAndLookupReturnExactDecl) {
    sema::ScopeStack scopes;
    sema::ScopeGuard guard{scopes};

    const auto x = MakeVarDecl(1, 1, ast::Type::Int, "x");
    EXPECT_EQ(scopes.Declare(x), nullptr);

    const auto entry = scopes.Lookup("x");
    ASSERT_TRUE(entry.has_value());
    EXPECT_EQ(entry->decl, &x);
    EXPECT_FALSE(entry->initializing);
}

TEST(ScopeStackTest, InnerScopeShadowsOuterAndGuardRestoresOuterBinding) {
    sema::ScopeStack scopes;
    sema::ScopeGuard outer_guard{scopes};

    const auto outer_x = MakeVarDecl(1, 1, ast::Type::Int, "x");
    EXPECT_EQ(scopes.Declare(outer_x), nullptr);

    {
        sema::ScopeGuard inner_guard{scopes};
        const auto       inner_x = MakeVarDecl(2, 5, ast::Type::Bool, "x");
        EXPECT_EQ(scopes.Declare(inner_x), nullptr);

        const auto inner_lookup = scopes.Lookup("x");
        ASSERT_TRUE(inner_lookup.has_value());
        EXPECT_EQ(inner_lookup->decl, &inner_x);
    }

    const auto outer_lookup = scopes.Lookup("x");
    ASSERT_TRUE(outer_lookup.has_value());
    EXPECT_EQ(outer_lookup->decl, &outer_x);
}

TEST(ScopeStackTest, RedeclarationInSameScopeReturnsPreviousWithoutOverwriting) {
    sema::ScopeStack scopes;
    sema::ScopeGuard guard{scopes};

    const auto first  = MakeVarDecl(1, 1, ast::Type::Int, "x");
    const auto second = MakeVarDecl(2, 1, ast::Type::Bool, "x");

    EXPECT_EQ(scopes.Declare(first), nullptr);
    EXPECT_EQ(scopes.Declare(second), &first);

    const auto entry = scopes.Lookup("x");
    ASSERT_TRUE(entry.has_value());
    EXPECT_EQ(entry->decl, &first);
}

TEST(ScopeStackTest, ControlBodyRejectsParentScopeRedeclarationAndPreservesBinding) {
    sema::ScopeStack scopes;
    sema::ScopeGuard for_guard{scopes};

    const auto init_i = MakeVarDecl(1, 6, ast::Type::Int, "i");
    EXPECT_EQ(scopes.Declare(init_i), nullptr);

    {
        sema::ScopeGuard body_guard{scopes, /*is_control_body=*/true};
        const auto       body_i = MakeVarDecl(2, 5, ast::Type::Bool, "i");
        EXPECT_EQ(scopes.Declare(body_i), &init_i);

        const auto entry = scopes.Lookup("i");
        ASSERT_TRUE(entry.has_value());
        EXPECT_EQ(entry->decl, &init_i);
    }
}

TEST(ScopeStackTest, ControlBodyAllowsShadowingGrandparentWhenParentIsEmpty) {
    sema::ScopeStack scopes;
    sema::ScopeGuard outer_guard{scopes};

    const auto outer_i = MakeVarDecl(1, 1, ast::Type::Int, "i");
    EXPECT_EQ(scopes.Declare(outer_i), nullptr);

    {
        // Models `for (i = 0; ...)` where the loop header scope declares no variable.
        sema::ScopeGuard for_guard{scopes};
        sema::ScopeGuard body_guard{scopes, /*is_control_body=*/true};

        const auto inner_i = MakeVarDecl(3, 5, ast::Type::Bool, "i");
        EXPECT_EQ(scopes.Declare(inner_i), nullptr);

        const auto entry = scopes.Lookup("i");
        ASSERT_TRUE(entry.has_value());
        EXPECT_EQ(entry->decl, &inner_i);
    }

    const auto outer_entry = scopes.Lookup("i");
    ASSERT_TRUE(outer_entry.has_value());
    EXPECT_EQ(outer_entry->decl, &outer_i);
}

TEST(ScopeStackTest, NestedBlockInsideControlBodyAllowsShadowingParentScope) {
    sema::ScopeStack scopes;
    sema::ScopeGuard for_guard{scopes};

    const auto init_i = MakeVarDecl(1, 6, ast::Type::Int, "i");
    EXPECT_EQ(scopes.Declare(init_i), nullptr);

    sema::ScopeGuard body_guard{scopes, /*is_control_body=*/true};
    {
        sema::ScopeGuard nested_guard{scopes, /*is_control_body=*/false};
        const auto       nested_i = MakeVarDecl(3, 9, ast::Type::Bool, "i");
        EXPECT_EQ(scopes.Declare(nested_i), nullptr);

        const auto nested_entry = scopes.Lookup("i");
        ASSERT_TRUE(nested_entry.has_value());
        EXPECT_EQ(nested_entry->decl, &nested_i);
    }

    const auto loop_entry = scopes.Lookup("i");
    ASSERT_TRUE(loop_entry.has_value());
    EXPECT_EQ(loop_entry->decl, &init_i);
}

TEST(ScopeStackTest, InitializingFlagShadowsOuterAndClearsOnMarkInitialized) {
    sema::ScopeStack scopes;
    sema::ScopeGuard outer_guard{scopes};

    const auto outer_x = MakeVarDecl(1, 1, ast::Type::Int, "x");
    EXPECT_EQ(scopes.Declare(outer_x), nullptr);

    {
        sema::ScopeGuard inner_guard{scopes};
        const auto       inner_x = MakeVarDecl(2, 5, ast::Type::Int, "x");
        EXPECT_EQ(scopes.Declare(inner_x, /*initializing=*/true), nullptr);

        const auto init_entry = scopes.Lookup("x");
        ASSERT_TRUE(init_entry.has_value());
        EXPECT_EQ(init_entry->decl, &inner_x);
        EXPECT_TRUE(init_entry->initializing);

        scopes.MarkInitialized("x");

        const auto ready_entry = scopes.Lookup("x");
        ASSERT_TRUE(ready_entry.has_value());
        EXPECT_EQ(ready_entry->decl, &inner_x);
        EXPECT_FALSE(ready_entry->initializing);
    }

    const auto outer_entry = scopes.Lookup("x");
    ASSERT_TRUE(outer_entry.has_value());
    EXPECT_EQ(outer_entry->decl, &outer_x);
    EXPECT_FALSE(outer_entry->initializing);
}

}  // namespace
