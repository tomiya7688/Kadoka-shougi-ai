#include "kadoka/kani_kani/stall_forecast.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::kanikani {

namespace {

// {
//   責務: [check_inputs: 停滞予測の入力が式に使える値か検査する],
//   引数: [inputs: 検査する入力],
//   処理: [1: 相手の固めの手数が1以上か確かめる] [2: 攻撃点の数が上限以下か確かめる],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [範囲外なら invalid_argument]
// }
void check_inputs(const StallInputs& inputs) {
    if (inputs.opponent_consolidation_moves < 1) {
        throw std::invalid_argument("opponent_consolidation_moves must be at least 1");
    }
    if (inputs.attack_fronts_left > kMaxAttackFronts) {
        throw std::invalid_argument("attack_fronts_left exceeds kMaxAttackFronts");
    }
}

} // namespace

StallForecast forecast_stall(const StallInputs& inputs) {
    check_inputs(inputs);
    const double resource_moves = static_cast<double>(inputs.remaining_attack_resources) * kMovesPerAttackResource;
    const double consolidation_moves = static_cast<double>(inputs.opponent_consolidation_moves);

    StallForecast forecast;
    forecast.moves_until_stall = std::min(resource_moves, consolidation_moves);
    forecast.stall_risk = std::clamp(1.0 - forecast.moves_until_stall / kStallHorizonMoves, 0.0, 1.0);
    return forecast;
}

StallResponse select_stall_response(const StallInputs& inputs, const StallForecast& forecast, double stall_high) {
    check_inputs(inputs);
    if (!std::isfinite(stall_high) || stall_high < 0.0 || stall_high > 1.0) {
        throw std::invalid_argument("stall_high must be finite and within [0, 1]");
    }
    if (forecast.stall_risk < stall_high) {
        return StallResponse::Continue;
    }
    if (inputs.counterattack_arrival_moves <= kEmergencyArrivalMoves) {
        return StallResponse::EmergencyKingSafety;
    }
    if (inputs.attack_fronts_left >= 2) {
        return StallResponse::ChangeAttackFront;
    }
    if (inputs.remaining_attack_resources >= 1) {
        return StallResponse::StructureConversion;
    }
    return StallResponse::Simplification;
}

} // namespace kadoka::kanikani
