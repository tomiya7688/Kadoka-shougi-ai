#include "kadoka/minimax_regret/pure_registry.hpp"

#include <array>
#include <stdexcept>
#include <string>

namespace kadoka::minimax_regret {
namespace {

// 登録表。先頭が主担当の Minimax Regret で、以降は比較のための参照（Reference）。
constexpr std::array<PureRegretEntry, 3> kEntries{{
    {"pure_minimax_regret_v1", "Tomiya pure minimax regret AI", "minimax_regret", true},
    {"pure_expected_regret_v1", "Tomiya pure expected regret AI", "expected_regret", false},
    {"pure_cvar_regret_v1", "Tomiya pure cvar regret AI", "cvar_regret", false},
}};

} // namespace

std::span<const PureRegretEntry> pure_regret_entries() {
    return kEntries;
}

std::unique_ptr<RegretCriterion> make_pure_regret_criterion(const std::string_view id) {
    for (const PureRegretEntry& entry : kEntries) {
        if (entry.id != id)
            continue;
        // 方式の名前ごとに、既定の値で集約方式を作る。
        if (entry.criterion == "minimax_regret")
            return std::make_unique<MinimaxRegretCriterion>();
        if (entry.criterion == "expected_regret")
            return std::make_unique<ExpectedRegretCriterion>();
        if (entry.criterion == "cvar_regret")
            return std::make_unique<CvarRegretCriterion>(kReferenceCvarAlpha);
        throw std::logic_error("registry entry has an unknown criterion");
    }
    throw std::invalid_argument("unregistered pure regret id: " + std::string(id));
}

} // namespace kadoka::minimax_regret
