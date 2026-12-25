#include "kadoka/game_discovery/discovery_dataset.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::game_discovery {

void validate_record(const DiscoveryRecord& record) {
    // 必須の識別名が空なら、後の集計で行動やモデルを区別できないため拒否する。
    if (record.proposed_action.empty())
        throw std::invalid_argument("提案行動は空であってはなりません");
    if (record.model_version.empty())
        throw std::invalid_argument("モデル版は空であってはなりません");
    // 確信度は確率として0以上1以下に限る。NaN もこの条件で拒否される。
    if (!(record.confidence >= 0.0 && record.confidence <= 1.0))
        throw std::invalid_argument("確信度は0以上1以下である必要があります");
    if (!std::isfinite(record.information_gain) || record.information_gain < 0.0)
        throw std::invalid_argument("情報利得は有限かつ0以上である必要があります");
    if (!std::isfinite(record.strategic_value))
        throw std::invalid_argument("戦略価値は有限である必要があります");
}

bool is_contradiction(std::optional<bool> predicted_legal, std::optional<bool> actual_legal) noexcept {
    // 予測か feedback が無ければ、比べられないので食い違いとはしない。
    if (!predicted_legal.has_value() || !actual_legal.has_value())
        return false;
    return predicted_legal.value() != actual_legal.value();
}

} // namespace kadoka::game_discovery
