#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <variant>

#include "ir/tac.h"

namespace opt::detail {

// Keys slots by full token (`(name, id)` for Var, `id` for Temp) with a kind
// tag so `a.0`, `a0.0`, and `t0` never alias.
struct PlaceHash {
    std::size_t operator()(const ir::Place& place) const noexcept {
        return std::visit(
            [](const auto& slot) -> std::size_t {
                using T = std::decay_t<decltype(slot)>;
                if constexpr (std::is_same_v<T, ir::Var>) {
                    const std::size_t h1 = std::hash<std::string_view>{}(slot.name);
                    const std::size_t h2 = std::hash<std::uint32_t>{}(slot.id);
                    const std::size_t h  = h1 ^ (h2 + 0x9e3779b9U + (h1 << 6U) + (h1 >> 2U));
                    return h ^ 0x1ULL;
                } else {
                    const std::size_t h = std::hash<std::uint32_t>{}(slot.id);
                    return h ^ (0x9e3779b9U + (h << 6U) + (h >> 2U));
                }
            },
            place);
    }
};

class RewriteBudget {
public:
    explicit RewriteBudget(std::optional<std::size_t> limit) : limit_{limit} {}

    [[nodiscard]] bool TryConsume() {
        if (limit_ && applied_ >= *limit_) {
            stopped_ = true;
            return false;
        }
        ++applied_;
        return true;
    }

    [[nodiscard]] std::size_t Applied() const noexcept { return applied_; }
    [[nodiscard]] bool        Stopped() const noexcept { return stopped_; }

private:
    std::optional<std::size_t> limit_;
    std::size_t                applied_ = 0;
    bool                       stopped_ = false;
};

using ReadCountMap = std::unordered_map<ir::Place, std::size_t, PlaceHash>;

[[nodiscard]] std::optional<ir::Place> AsPlace(const ir::Operand& operand);
[[nodiscard]] ReadCountMap             CountReads(const ir::Program& program);

bool RunConstFold(ir::Program& program, RewriteBudget& budget);
bool RunCfgCleanup(ir::Program& program, RewriteBudget& budget);
bool RunDce(ir::Program& program, RewriteBudget& budget);
bool RunCopyFusion(ir::Program& program, RewriteBudget& budget);

}  // namespace opt::detail
