#include "kadoka/punishability/punishability.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace kadoka::punishability {
namespace {

/*
{
  "責務": { "is_unit_interval": "値が有限で0以上1以下か判定する" },
  "処理": ["有限性を確認する", "0以上1以下か確認する"],
  "引数": { "value": "判定する値" },
  "戻り値": { "result": "範囲内なら真" }
}
*/
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": { "is_value_range": "評価値が有限で -1 以上 1 以下か判定する" },
  "処理": ["有限性を確認する", "値域 [kValueMin, kValueMax] に入るか確認する"],
  "引数": { "value": "判定する評価値" },
  "戻り値": { "result": "範囲内なら真" }
}
*/
bool is_value_range(const double value) {
    return std::isfinite(value) && value >= kValueMin && value <= kValueMax;
}

} // namespace

double punishability_degree(const double move_value, std::span<const double> reply_values) {
    // 手の評価は有限かつ値域内でなければ計算できない
    if (!is_value_range(move_value))
        throw std::invalid_argument("move_value must be finite and within [-1, 1]");
    // 応手が無いと最善応手の評価が定まらない
    if (reply_values.empty())
        throw std::invalid_argument("reply_values must not be empty");

    // 相手にとって最も有利な応手（手番側から見て最小の評価）を探す
    double worst_reply = std::numeric_limits<double>::infinity();
    for (const double reply : reply_values) {
        if (!is_value_range(reply))
            throw std::invalid_argument("reply_values must be finite and within [-1, 1]");
        worst_reply = std::min(worst_reply, reply);
    }

    // 評価差の最大は値域の幅 2 であるため、差をその幅で割って 0 以上 1 以下にする
    const double width = kValueMax - kValueMin;
    const double raw = (move_value - worst_reply) / width;
    // 相手が報復できない（差が0以下）場合は度合い0、上限を超えないよう1で切り詰める
    return std::clamp(raw, 0.0, 1.0);
}

void validate_punishability_config(const PunishabilityConfig& config) {
    if (!is_unit_interval(config.min_degree))
        throw std::invalid_argument("min_degree must be finite and within [0, 1]");
}

std::optional<PunishabilityTarget> to_punishability_target(const std::string& candidate_action, const double move_value,
                                                           std::span<const double> reply_values,
                                                           const PunishabilityConfig& config) {
    // 空の候補手は教師の対象を特定できないため拒否する
    if (candidate_action.empty())
        throw std::invalid_argument("candidate_action must not be empty");
    validate_punishability_config(config);

    const double degree = punishability_degree(move_value, reply_values);
    // 採用条件: 度合いは0より大きく、かつ閾値以上であること
    if (!(degree > 0.0 && degree >= config.min_degree))
        return std::nullopt;

    PunishabilityTarget target;
    target.candidate_action = candidate_action;
    target.degree = degree;
    // 重みは度合いそのもの。度合いが大きい手ほど教師として強く扱う
    target.weight = degree;
    target.source = kSourceCounterfactual;
    return target;
}

} // namespace kadoka::punishability
