#include "kadoka/confidence_router/confidence_router.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::confidence_router {
namespace {

/*
{
  "責務": "validate_router_config: 振り分けの境界値が有効範囲にあるかを確かめる",
  "処理": [
    "各境界が有限値か確かめる",
    "0 <= escalate_below <= accept_at_or_above <= 1 を確かめる"
  ],
  "引数": { "config": "検査する境界値" },
  "戻り値": { "なし": "有効なら何もしない" },
  "副作用": "なし",
  "エラー": {
    "invalid_argument": "境界値が有限でない、または順序・範囲が不正"
  }
}
*/
void validate_router_config(const ConfidenceRouterConfig& config) {
    // 境界値は有限値で、0 以上 1 以下の範囲に順に並んでいる必要がある
    if (!std::isfinite(config.accept_at_or_above) || !std::isfinite(config.escalate_below))
        throw std::invalid_argument("router thresholds must be finite");
    if (config.escalate_below < 0.0 || config.escalate_below > config.accept_at_or_above ||
        config.accept_at_or_above > 1.0)
        throw std::invalid_argument("router thresholds must satisfy 0 <= escalate_below <= accept_at_or_above <= 1");
}

/*
{
  "責務": "validate_meta_config: 段階の境界が順に並んでいるかを確かめる",
  "処理": [
    "opening_end_ply が endgame_start_ply 以下か確かめる"
  ],
  "引数": { "config": "検査する段階の境界" },
  "戻り値": { "なし": "有効なら何もしない" },
  "副作用": "なし",
  "エラー": {
    "invalid_argument": "opening_end_ply が endgame_start_ply より大きい"
  }
}
*/
void validate_meta_config(const MetaSelectorConfig& config) {
    if (config.opening_end_ply > config.endgame_start_ply)
        throw std::invalid_argument("opening_end_ply must not exceed endgame_start_ply");
}

} // namespace

ConfidenceRoute route_by_confidence(const std::optional<double> confidence, const ConfidenceRouterConfig& config) {
    validate_router_config(config);
    // 確信度が無い時は、根拠なしに速い手法を採用しないよう既定の退避へ回す
    if (!confidence.has_value())
        return ConfidenceRoute::kFallback;
    const double value = *confidence;
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument("confidence must be finite and within [0, 1]");
    // 境界ちょうどは採用側（以上）と延長側（未満）の定義どおりに振り分ける
    if (value >= config.accept_at_or_above)
        return ConfidenceRoute::kAccept;
    if (value < config.escalate_below)
        return ConfidenceRoute::kEscalate;
    return ConfidenceRoute::kStandard;
}

GamePhase phase_of_ply(const std::uint32_t ply, const MetaSelectorConfig& config) {
    validate_meta_config(config);
    if (ply < config.opening_end_ply)
        return GamePhase::kOpening;
    if (ply >= config.endgame_start_ply)
        return GamePhase::kEndgame;
    return GamePhase::kMidgame;
}

std::size_t select_specialist(const std::uint32_t ply, const MetaSelectorConfig& config, const SpecialistSlots& slots) {
    switch (phase_of_ply(ply, config)) {
    case GamePhase::kOpening:
        return slots.opening;
    case GamePhase::kMidgame:
        return slots.midgame;
    case GamePhase::kEndgame:
        return slots.endgame;
    }
    // 上の switch は全区分を網羅しており、ここには到達しない
    throw std::logic_error("unreachable game phase");
}

} // namespace kadoka::confidence_router
