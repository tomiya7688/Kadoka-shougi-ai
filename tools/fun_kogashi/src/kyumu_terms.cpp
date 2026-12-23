#include "kadoka/kogashi/kyumu_terms.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::kogashi {

namespace {

// {
//   責務: [require_unit: 値が 0〜1 の有限値であることを検証する],
//   引数: [value: 検証する値] [name: エラー文に出す項の名前],
//   処理: [1: 有限でないか範囲外なら std::invalid_argument を送出する]
// }
void require_unit(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " は 0〜1 の有限値である必要があります");
    }
}

// {
//   責務: [require_nonnegative: 値が 0以上の有限値であることを検証する],
//   引数: [value: 検証する値] [name: エラー文に出す項の名前],
//   処理: [1: 有限でないか負なら std::invalid_argument を送出する]
// }
void require_nonnegative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " は 0以上の有限値である必要があります");
    }
}

// {
//   責務: [require_units: 複数の項を 0〜1 の有限値として検証する],
//   引数: [values: 検証する項の値と名前の組],
//   処理: [1: 各項について require_unit を呼ぶ]
// }
void require_units(std::initializer_list<std::pair<double, const char*>> values) {
    for (const auto& item : values) {
        require_unit(item.first, item.second);
    }
}

// {
//   責務: [require_weights: 重みが 0以上の有限値であることを検証する],
//   引数: [weights: 検証する重み],
//   処理: [1: positive と negative を require_nonnegative で検証する]
// }
void require_weights(const KyumuWeights& weights) {
    require_nonnegative(weights.positive, "positive 重み");
    require_nonnegative(weights.negative, "negative 重み");
}

} // namespace

double entering_king_value(const EnteringKingTerms& terms, const KyumuWeights& weights) {
    require_weights(weights);
    require_units({
        {terms.entry_probability, "entry_probability"},
        {terms.survival_after_entry, "survival_after_entry"},
        {terms.enemy_camp_mobility, "enemy_camp_mobility"},
        {terms.piece_point_retention, "piece_point_retention"},
        {terms.supporting_piece_penetration, "supporting_piece_penetration"},
        {terms.declaration_feasibility, "declaration_feasibility"},
        {terms.opponent_mate_difficulty, "opponent_mate_difficulty"},
        {terms.entry_trap_risk, "entry_trap_risk"},
        {terms.material_deficit, "material_deficit"},
        {terms.counter_declaration_risk, "counter_declaration_risk"},
    });
    const double positives = terms.entry_probability + terms.survival_after_entry + terms.enemy_camp_mobility +
                             terms.piece_point_retention + terms.supporting_piece_penetration +
                             terms.declaration_feasibility + terms.opponent_mate_difficulty;
    const double negatives = terms.entry_trap_risk + terms.material_deficit + terms.counter_declaration_risk;
    return weights.positive * positives - weights.negative * negatives;
}

double active_king_value(const ActiveKingTerms& terms, const KyumuWeights& weights) {
    require_weights(weights);
    require_units({
        {terms.support_value, "support_value"},
        {terms.capture_value, "capture_value"},
        {terms.space_gain, "space_gain"},
        {terms.opponent_restriction, "opponent_restriction"},
        {terms.escort_synergy, "escort_synergy"},
        {terms.endgame_activation, "endgame_activation"},
        {terms.check_exposure, "check_exposure"},
        {terms.mate_risk, "mate_risk"},
        {terms.escape_loss, "escape_loss"},
        {terms.tactical_fragility, "tactical_fragility"},
    });
    const double positives = terms.support_value + terms.capture_value + terms.space_gain + terms.opponent_restriction +
                             terms.escort_synergy + terms.endgame_activation;
    const double negatives = terms.check_exposure + terms.mate_risk + terms.escape_loss + terms.tactical_fragility;
    return weights.positive * positives - weights.negative * negatives;
}

double check_tax(const CheckTaxTerms& terms) {
    require_nonnegative(terms.expected_forced_king_moves, "expected_forced_king_moves");
    require_units({
        {terms.initiative_loss, "initiative_loss"},
        {terms.route_disruption, "route_disruption"},
        {terms.mate_escalation_risk, "mate_escalation_risk"},
    });
    return terms.expected_forced_king_moves + terms.initiative_loss + terms.route_disruption +
           terms.mate_escalation_risk;
}

bool should_push_forward(double forward_value, double tax) {
    if (!std::isfinite(forward_value) || !std::isfinite(tax)) {
        throw std::invalid_argument("forward_value と tax は有限値である必要があります");
    }
    return forward_value > tax;
}

double corridor_score(const CorridorTerms& terms) {
    require_units({
        {terms.forward_progress, "forward_progress"},
        {terms.escort_density, "escort_density"},
        {terms.local_control, "local_control"},
        {terms.retreat_options, "retreat_options"},
        {terms.check_probability, "check_probability"},
        {terms.mate_probability, "mate_probability"},
        {terms.tactical_cutoff, "tactical_cutoff"},
    });
    const double gains = terms.forward_progress + terms.escort_density + terms.local_control + terms.retreat_options;
    const double losses = terms.check_probability + terms.mate_probability + terms.tactical_cutoff;
    return gains - losses;
}

double identity_score(const IdentityTerms& terms) {
    require_nonnegative(terms.king_forward_progress, "king_forward_progress");
    require_nonnegative(terms.front_king_duration, "front_king_duration");
    require_nonnegative(terms.active_king_contribution, "active_king_contribution");
    return terms.king_forward_progress + terms.front_king_duration + terms.active_king_contribution;
}

// {
//   責務: [validate_objective_config: 目的の設定が矛盾しないことを検証する],
//   引数: [config: 検証する設定],
//   処理: [1: λ・λmin・λmax・step が有限で 0以上か調べる] [2: λmin <= λ <= λmax を調べる] [3: safety_floor が 0〜1 か調べる]
// }
static void validate_objective_config(const ObjectiveConfig& config) {
    require_nonnegative(config.lambda_min, "lambda_min");
    require_nonnegative(config.lambda_max, "lambda_max");
    require_nonnegative(config.lambda_step, "lambda_step");
    require_nonnegative(config.lambda, "lambda");
    if (config.lambda_min > config.lambda_max) {
        throw std::invalid_argument("lambda_min は lambda_max 以下である必要があります");
    }
    if (config.lambda < config.lambda_min || config.lambda > config.lambda_max) {
        throw std::invalid_argument("lambda は lambda_min〜lambda_max の範囲内である必要があります");
    }
    require_unit(config.safety_floor, "safety_floor");
}

std::optional<double> constrained_objective(double win_value, double identity, double tactical_safety,
                                            bool identity_kept, const ObjectiveConfig& config) {
    validate_objective_config(config);
    if (!std::isfinite(win_value)) {
        throw std::invalid_argument("win_value は有限値である必要があります");
    }
    require_nonnegative(identity, "identity");
    require_unit(tactical_safety, "tactical_safety");
    if (!identity_kept) {
        return std::nullopt; // 戦法の同一性を外れる手は制約違反として除外する
    }
    if (tactical_safety < config.safety_floor) {
        return std::nullopt; // 戦術的安全性が下限未満の手は選ばない
    }
    return win_value + config.lambda * identity;
}

double adjust_lambda(const ObjectiveConfig& config, double signal) {
    validate_objective_config(config);
    if (!std::isfinite(signal) || signal < -1.0 || signal > 1.0) {
        throw std::invalid_argument("signal は -1〜1 の有限値である必要があります");
    }
    const double moved = config.lambda + config.lambda_step * signal;
    return std::clamp(moved, config.lambda_min, config.lambda_max);
}

} // namespace kadoka::kogashi
