#include "kadoka/ikki/ikki_policy.hpp"

#include <stdexcept>

namespace kadoka::ikki {

namespace {

// {
//   責務: [in_unit_interval: 値が 0 以上 1 以下かを返す],
//   処理: [1: 値が範囲内なら true を返す]
// }
bool in_unit_interval(double value) {
    return value >= 0.0 && value <= 1.0;
}

// {
//   責務: [check_candidate: 候補の確率が範囲内かを検査する],
//   処理: [1: repetition が None のときだけ win と loss を確かめる]
// }
void check_candidate(const IkkiCandidate& candidate) {
    if (candidate.repetition != RepetitionOutcome::None) {
        return;
    }
    if (!in_unit_interval(candidate.win) || !in_unit_interval(candidate.loss)) {
        throw std::invalid_argument("ikki: win and loss must be within [0, 1]");
    }
}

} // namespace

Objective objective_for_side(bool is_sente) {
    // 先手は勝ちに行き、後手は千日手到達を主目的にする（#356 1 節）
    return is_sente ? Objective::WinSeeking : Objective::RepetitionSeeking;
}

void validate_config(const IkkiConfig& config) {
    const double unit_values[] = {config.w_draw,
                                  config.w_win,
                                  config.w_loss,
                                  config.practical_win_threshold,
                                  config.forced_draw_threshold,
                                  config.stable_draw_threshold,
                                  config.losing_cycle_threshold};
    for (const double value : unit_values) {
        if (!in_unit_interval(value)) {
            throw std::invalid_argument("ikki: config weights and thresholds must be within [0, 1]");
        }
    }
    if (!(config.perpetual_penalty >= 0.0)) {
        throw std::invalid_argument("ikki: perpetual_penalty must be non-negative");
    }
}

double sente_utility(const IkkiCandidate& candidate, const IkkiConfig& config) {
    validate_config(config);
    check_candidate(candidate);
    // 先手は千日手に加点しない。千日手は 0 として扱う（#356 14 節）
    switch (candidate.repetition) {
    case RepetitionOutcome::Draw:
        return 0.0;
    case RepetitionOutcome::MoverWins:
        return 1.0;
    case RepetitionOutcome::MoverLoses:
        return -1.0;
    case RepetitionOutcome::None:
        break;
    }
    return candidate.win - candidate.loss;
}

double gote_utility(const IkkiCandidate& candidate, const IkkiConfig& config) {
    validate_config(config);
    check_candidate(candidate);
    double draw = 0.0;
    double win = candidate.win;
    double loss = candidate.loss;
    double penalty = 0.0;
    switch (candidate.repetition) {
    case RepetitionOutcome::Draw:
        draw = 1.0;
        win = 0.0;
        loss = 0.0;
        break;
    case RepetitionOutcome::MoverWins:
        win = 1.0;
        loss = 0.0;
        break;
    case RepetitionOutcome::MoverLoses:
        // 連続王手の反則は引き分けではなく負けとして扱い、罰を与える（#356 6 節）
        win = 0.0;
        loss = 1.0;
        penalty = config.perpetual_penalty;
        break;
    case RepetitionOutcome::None:
        break;
    }
    return config.w_draw * draw + config.w_win * win - config.w_loss * loss - penalty;
}

double ikki_utility(Objective objective, const IkkiCandidate& candidate, const IkkiConfig& config) {
    if (objective == Objective::WinSeeking) {
        return sente_utility(candidate, config);
    }
    return gote_utility(candidate, config);
}

CycleQuality classify_cycle(const CycleFacts& facts, const IkkiConfig& config) {
    validate_config(config);
    if (!in_unit_interval(facts.p_draw) || !in_unit_interval(facts.p_loss_after_escape)) {
        throw std::invalid_argument("ikki: cycle probabilities must be within [0, 1]");
    }
    if (facts.illegal_perpetual) {
        return CycleQuality::IllegalPerpetualCheck;
    }
    if (facts.p_loss_after_escape >= config.losing_cycle_threshold) {
        return CycleQuality::LosingCycle;
    }
    if (facts.p_draw >= config.forced_draw_threshold) {
        return CycleQuality::Forced;
    }
    if (facts.p_draw >= config.stable_draw_threshold) {
        return CycleQuality::Stable;
    }
    return CycleQuality::Fragile;
}

double cycle_quality_value(const CycleFacts& facts, const IkkiConfig& config) {
    validate_config(config);
    if (!in_unit_interval(facts.p_draw) || !in_unit_interval(facts.p_loss_after_escape)) {
        throw std::invalid_argument("ikki: cycle probabilities must be within [0, 1]");
    }
    const double penalty = facts.illegal_perpetual ? config.perpetual_penalty : 0.0;
    return facts.p_draw - facts.p_loss_after_escape - penalty;
}

IkkiChoice choose_ikki_move(Objective objective, SennichiteMode mode, std::span<const IkkiCandidate> candidates,
                            const IkkiConfig& config) {
    validate_config(config);
    if (objective == Objective::RepetitionSeeking && mode == SennichiteMode::Strict &&
        !(config.w_draw > config.w_win)) {
        throw std::invalid_argument("ikki: strict sennichite requires w_draw > w_win");
    }
    IkkiChoice choice{};
    if (candidates.empty()) {
        return choice;
    }
    // 順位は（明白な勝ち、効用）の組。先に並んだ候補を優先するため、より大きい場合だけ置き換える
    bool has_best = false;
    bool best_clear_win = false;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const IkkiCandidate& candidate = candidates[index];
        const double utility = ikki_utility(objective, candidate, config);
        // 後手の Practical だけ、勝ちが明白な手を千日手より先に選ぶ（#356 10 節）
        const bool clear_win =
            objective == Objective::RepetitionSeeking && mode == SennichiteMode::Practical &&
            (candidate.repetition == RepetitionOutcome::MoverWins ||
             (candidate.repetition == RepetitionOutcome::None && candidate.win >= config.practical_win_threshold));
        const bool better =
            !has_best || (clear_win && !best_clear_win) || (clear_win == best_clear_win && utility > choice.utility);
        if (better) {
            has_best = true;
            best_clear_win = clear_win;
            choice.index = index;
            choice.utility = utility;
        }
    }
    return choice;
}

} // namespace kadoka::ikki
