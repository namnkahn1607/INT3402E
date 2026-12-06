#pragma once

#include <cstddef>
#include <optional>

#include "ir/tac.h"

namespace opt {

// Internal controls for bisection and Section 10 per-pass ablation.
struct OptimizeOptions {
    bool                       enable_const_fold  = true;
    bool                       enable_cfg_cleanup = true;
    bool                       enable_dce         = true;
    bool                       enable_copy_fusion = true;
    std::optional<std::size_t> bisect_limit       = std::nullopt;
};

struct OptimizeStats {
    std::size_t rounds           = 0;
    std::size_t rewrites_applied = 0;
    bool        hit_bisect_limit = false;
};

// Transforms `program` in-place into equivalent TAC.
// Preconditions: `program` is well-formed per docs/TAC.md rules 1-7 and no
// valid execution reads an unwritten slot (docs/optimization.md Section 4).
OptimizeStats Optimize(ir::Program& program, OptimizeOptions options = {});

}  // namespace opt
