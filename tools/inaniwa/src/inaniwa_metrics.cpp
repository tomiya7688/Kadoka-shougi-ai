#include "kadoka/inaniwa/inaniwa_metrics.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::inaniwa {

namespace {

/* {
  "責務": "値が有限で [0, 1] の範囲にあることを確かめ、外れていれば拒否する",
  "処理": ["1: NaN と無限大を拒否する", "2: 範囲外を拒否する"],
  "引数": {"value": "検査する値", "name": "エラー文に出す項目名"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "範囲外または非有限なら std::invalid_argument を送出する"
} */
void require_unit(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " は有限かつ [0, 1] の範囲で指定してください");
}

/* {
  "責務": "値が有限で 0 以上であることを確かめ、そうでなければ拒否する",
  "処理": ["1: NaN と無限大を拒否する", "2: 負の値を拒否する"],
  "引数": {"value": "検査する値", "name": "エラー文に出す項目名"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "負または非有限なら std::invalid_argument を送出する"
} */
void require_non_negative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " は有限かつ 0 以上で指定してください");
}

/* {
  "責務": "整数が 0 以上であることを確かめ、そうでなければ拒否する",
  "処理": ["1: 負の値を拒否する"],
  "引数": {"value": "検査する値", "name": "エラー文に出す項目名"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "負なら std::invalid_argument を送出する"
} */
void require_count(int value, const char* name) {
    if (value < 0)
        throw std::invalid_argument(std::string(name) + " は 0 以上で指定してください");
}

} // namespace

std::string_view to_string(Provenance provenance) noexcept {
    switch (provenance) {
    case Provenance::SourceConfirmed:
        return "source_confirmed";
    case Provenance::Reconstructed:
        return "reconstructed";
    case Provenance::AiGenerated:
        return "ai_generated";
    }
    return "unknown";
}

std::string_view to_string(TimeControl control) noexcept {
    switch (control) {
    case TimeControl::NoIncrement:
        return "no_increment";
    case TimeControl::Increment:
        return "increment";
    case TimeControl::Byoyomi:
        return "byoyomi";
    case TimeControl::FixedPerMove:
        return "fixed_per_move";
    case TimeControl::LongTime:
        return "long_time";
    case TimeControl::Consultation:
        return "consultation";
    case TimeControl::Analysis:
        return "analysis";
    }
    return "unknown";
}

int waiting_reserve(const WaitingCounts& counts) {
    require_count(counts.safe_reversible_moves, "safe_reversible_moves");
    require_count(counts.safe_piece_shuffles, "safe_piece_shuffles");
    require_count(counts.tempo_neutral_rearrangements, "tempo_neutral_rearrangements");
    return counts.safe_reversible_moves + counts.safe_piece_shuffles + counts.tempo_neutral_rearrangements;
}

bool is_repetition_farming(int waiting_cycles, const RepetitionPolicy& policy) {
    require_count(waiting_cycles, "waiting_cycles");
    require_count(policy.max_waiting_cycles, "max_waiting_cycles");
    return waiting_cycles > policy.max_waiting_cycles;
}

double break_responsibility(const BreakResponsibilityInput& input) {
    require_non_negative(input.self_useful_waiting, "self_useful_waiting");
    require_non_negative(input.opponent_useful_waiting, "opponent_useful_waiting");
    require_non_negative(input.opponent_safe_improvement, "opponent_safe_improvement");
    require_non_negative(input.opponent_attack_preparation, "opponent_attack_preparation");
    require_non_negative(input.opponent_irreversible_commitment, "opponent_irreversible_commitment");
    require_non_negative(input.self_structure_decay, "self_structure_decay");

    // 分子: 自分の待機資源と相手の打開圧の和。
    const double numerator =
        input.self_useful_waiting + input.opponent_attack_preparation + input.opponent_irreversible_commitment;
    // 分母: 分子に、相手が待てる資源と自分の崩れを加えた和。分子以上になる。
    const double denominator =
        numerator + input.opponent_useful_waiting + input.opponent_safe_improvement + input.self_structure_decay;
    // 双方に資源が無い局面は中立の値を返す。
    if (denominator <= 0.0)
        return 0.5; // 仮の値（#347）。実測後に定める
    return std::clamp(numerator / denominator, 0.0, 1.0);
}

double forced_commitment(const ForcedCommitmentInput& input, const ForcedCommitmentConfig& config) {
    require_count(input.irreversible_pawn_pushes, "irreversible_pawn_pushes");
    require_count(input.sacrifices, "sacrifices");
    require_count(input.structure_weakening, "structure_weakening");
    require_count(input.king_exposure, "king_exposure");
    require_count(input.overextension, "overextension");
    if (!std::isfinite(config.full_value) || config.full_value <= 0.0)
        throw std::invalid_argument("full_value は有限かつ正の値で指定してください");

    const int total = input.irreversible_pawn_pushes + input.sacrifices + input.structure_weakening +
                      input.king_exposure + input.overextension;
    return std::clamp(static_cast<double>(total) / config.full_value, 0.0, 1.0);
}

CounterattackDecision counterattack_trigger(const CounterattackInput& input, const CounterattackConfig& config) {
    require_unit(input.opponent_overextension, "opponent_overextension");
    require_unit(input.exposed_king, "exposed_king");
    require_unit(input.exhausted_attackers, "exhausted_attackers");
    require_unit(input.tactical_gain, "tactical_gain");
    require_unit(input.identity_exit_cost, "identity_exit_cost");
    if (!std::isfinite(config.threshold))
        throw std::invalid_argument("threshold は有限の値で指定してください");

    CounterattackDecision decision;
    decision.value = input.opponent_overextension + input.exposed_king + input.exhausted_attackers +
                     input.tactical_gain - input.identity_exit_cost;
    decision.triggered = decision.value >= config.threshold;
    return decision;
}

ExitResult decide_exit(const ExitInput& input, const ExitConfig& config) {
    require_unit(input.stay_value, "stay_value");
    require_unit(input.exit_value, "exit_value");
    require_unit(input.pwin, "pwin");
    require_unit(input.tactical_safety, "tactical_safety");
    require_unit(config.pwin_floor, "pwin_floor");
    require_unit(config.safety_floor, "safety_floor");

    // ハードな下限を、価値の比較より先に適用する。
    if (input.pwin < config.pwin_floor || input.tactical_safety < config.safety_floor)
        return {ExitDecision::Exit, ExitReason::HardFloor};
    // 離脱の価値が維持の価値を上回るときだけ離脱する。同点は維持する。
    if (input.exit_value > input.stay_value)
        return {ExitDecision::Exit, ExitReason::ValueComparison};
    return {ExitDecision::Stay, ExitReason::StayKept};
}

std::optional<double> loss_to_draw_conversion(int losses, int converted_to_draw) {
    require_count(losses, "losses");
    require_count(converted_to_draw, "converted_to_draw");
    if (converted_to_draw > losses)
        throw std::invalid_argument("converted_to_draw は losses を超えられません");
    if (losses == 0)
        return std::nullopt;
    return static_cast<double>(converted_to_draw) / static_cast<double>(losses);
}

double inaniwa_affinity(const TerritoryFeatures& features) {
    require_unit(features.pawn_line_preservation, "pawn_line_preservation");
    require_unit(features.low_rank_compactness, "low_rank_compactness");
    require_unit(features.waiting_move_availability, "waiting_move_availability");
    require_unit(features.opponent_break_availability, "opponent_break_availability");
    require_unit(features.king_exposure, "king_exposure");
    require_unit(features.long_range_penetration_risk, "long_range_penetration_risk");

    // 6項目を平均する。等しい重みは仮の値（#347）で、設定化は後続。
    const double sum = features.pawn_line_preservation + features.low_rank_compactness +
                       features.waiting_move_availability + (1.0 - features.opponent_break_availability) +
                       (1.0 - features.king_exposure) + (1.0 - features.long_range_penetration_risk);
    return std::clamp(sum / 6.0, 0.0, 1.0); // 仮の重み（#347）
}

} // namespace kadoka::inaniwa
