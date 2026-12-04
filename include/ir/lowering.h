#pragma once

#include "ast/translation_unit.h"
#include "ir/tac.h"

namespace ir {

// Lowers a semantically valid AST (annotated by `sema::SemanticAnalyzer` with
// no diagnostics) into flat TAC instructions. Missing semantic annotations
// are treated as internal compiler errors.
[[nodiscard]] Program Lower(const ast::TranslationUnit& unit);

}  // namespace ir
