#include "kadoka/mahiru/risk_policy.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::mahiru {
namespace {

/*
{
  "責務": { "validate_context": "局面文脈の数値が範囲内かを検査する" },
  "処理": ["1: advantage は有限かつ [-1, 1]、time_remaining_ratio と uncertainty は有限かつ [0, 1] を確認する"],
  "引数": { "context": "検査する局面文脈" },
  "戻り値": "なし。不正なら std::invalid_argument"
}
*/
void validate_context(const RiskContext& context) {
    if (!std::isfinite(context.advantage) || context.advantage < -1.0 || context.advantage > 1.0)
        throw std::invalid_argument("advantage は [-1, 1] の有限値である必要があります");
    if (!std::isfinite(context.time_remaining_ratio) || context.time_remaining_ratio < 0.0 ||
        context.time_remaining_ratio > 1.0)
        throw std::invalid_argument("time_remaining_ratio は [0, 1] の有限値である必要があります");
    if (!std::isfinite(context.uncertainty) || context.uncertainty < 0.0 || context.uncertainty > 1.0)
        throw std::invalid_argument("uncertainty は [0, 1] の有限値である必要があります");
}

/*
{
  "責務": { "regime_name": "リスク方針の区分を trace 用の名前にする" },
  "処理": ["1: 区分ごとの固定名を返す"],
  "引数": { "regime": "区分" },
  "戻り値": "固定名"
}
*/
std::string regime_name(const RiskRegime regime) {
    switch (regime) {
    case RiskRegime::Winning:
        return "winning";
    case RiskRegime::Even:
        return "even";
    case RiskRegime::Losing:
        return "losing";
    case RiskRegime::Endgame:
        return "endgame";
    }
    throw std::invalid_argument("未知のリスク方針の区分です");
}

/*
{
  "責務": { "reason_name": "選択理由を trace 用の名前にする" },
  "処理": ["1: 理由ごとの固定名を返す"],
  "引数": { "reason": "選択理由" },
  "戻り値": "固定名"
}
*/
std::string reason_name(const SelectionReason reason) {
    switch (reason) {
    case SelectionReason::ForcedWin:
        return "forced_win";
    case SelectionReason::ForcedLossOnly:
        return "forced_loss_only";
    case SelectionReason::PolicyScore:
        return "policy_score";
    }
    throw std::invalid_argument("未知の選択理由です");
}

} // namespace

RiskPolicyParams default_risk_policy_params() {
    // 数値はすべて仮の値 #308。主担当の承認後に確定する
    return RiskPolicyParams{};
}

void validate_risk_policy_params(const RiskPolicyParams& params) {
    const auto check_range = [](const double value, const double low, const double high, const char* name) {
        if (!std::isfinite(value) || value < low || value > high)
            throw std::invalid_argument(std::string(name) + " の範囲が不正です");
    };
    check_range(params.winning_advantage, -1.0, 1.0, "winning_advantage");
    check_range(params.losing_advantage, -1.0, 1.0, "losing_advantage");
    check_range(params.tail_weight, 0.0, 1.0, "tail_weight");
    if (!std::isfinite(params.tail_alpha) || params.tail_alpha <= 0.0 || params.tail_alpha > 1.0)
        throw std::invalid_argument("tail_alpha は (0, 1] の範囲である必要があります");
    if (!std::isfinite(params.levels.downside_level) || !std::isfinite(params.levels.upside_level))
        throw std::invalid_argument("下振れ・上振れの水準は有限値である必要があります");
    if (!(params.losing_advantage < params.winning_advantage))
        throw std::invalid_argument("劣勢の境界は優勢の境界より小さい必要があります");
}

RiskRegime choose_regime(const RiskContext& context, const RiskPolicyParams& params) {
    validate_context(context);
    validate_risk_policy_params(params);
    if (context.phase == GamePhase::Endgame)
        return RiskRegime::Endgame;
    if (context.advantage >= params.winning_advantage)
        return RiskRegime::Winning;
    if (context.advantage <= params.losing_advantage)
        return RiskRegime::Losing;
    return RiskRegime::Even;
}

double score_candidate(const OutcomeDistribution& distribution, const RiskRegime regime,
                       const RiskPolicyParams& params) {
    validate_risk_policy_params(params);
    const DistributionMetrics metrics = measure_distribution(distribution, params.levels, params.tail_alpha);
    const double w = params.tail_weight;
    switch (regime) {
    case RiskRegime::Winning:
        return (1.0 - w) * metrics.expected_value + w * metrics.cvar_lower;
    case RiskRegime::Even:
        return metrics.win_probability;
    case RiskRegime::Losing:
        return (1.0 - w) * metrics.expected_value + w * metrics.cvar_upper;
    case RiskRegime::Endgame:
        return metrics.expected_value;
    }
    throw std::invalid_argument("未知のリスク方針の区分です");
}

RiskDecision select_risk_move(std::span<const RiskCandidate> candidates, const RiskContext& context,
                              const RiskPolicyParams& params) {
    if (candidates.empty())
        throw std::invalid_argument("候補手が空です");
    validate_context(context);
    validate_risk_policy_params(params);
    for (const RiskCandidate& candidate : candidates)
        validate_distribution(candidate.distribution);

    const RiskRegime regime = choose_regime(context, params);
    RiskDecision decision;
    decision.regime = regime;

    // 1. 強制勝ちは手数の最も短いもの（同じなら添字の小さいもの）を選ぶ
    std::optional<std::size_t> best_win;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i].forced != ForcedResult::Win)
            continue;
        if (!best_win || candidates[i].forced_plies < candidates[*best_win].forced_plies)
            best_win = i;
    }
    if (best_win) {
        decision.index = *best_win;
        decision.score = 1.0;
        decision.reason = SelectionReason::ForcedWin;
    } else {
        // 2. 全候補が強制負けなら、負けを最も遅らせる（手数の最も長い）ものを選ぶ
        bool all_forced_loss = true;
        for (const RiskCandidate& candidate : candidates) {
            if (candidate.forced != ForcedResult::Loss)
                all_forced_loss = false;
        }
        if (all_forced_loss) {
            std::size_t best = 0;
            for (std::size_t i = 1; i < candidates.size(); ++i) {
                if (candidates[i].forced_plies > candidates[best].forced_plies)
                    best = i;
            }
            decision.index = best;
            decision.score = -1.0;
            decision.reason = SelectionReason::ForcedLossOnly;
        } else {
            // 3. 強制負けを除き、区分の点数が最大の候補を選ぶ（同点は添字の小さい方）
            bool found = false;
            for (std::size_t i = 0; i < candidates.size(); ++i) {
                if (candidates[i].forced == ForcedResult::Loss)
                    continue;
                const double score = score_candidate(candidates[i].distribution, regime, params);
                if (!found || score > decision.score) {
                    decision.index = i;
                    decision.score = score;
                    found = true;
                }
            }
            decision.reason = SelectionReason::PolicyScore;
        }
    }

    decision.trace = "regime=" + regime_name(regime) + ";reason=" + reason_name(decision.reason) +
                     ";index=" + std::to_string(decision.index) + ";score=" + std::to_string(decision.score) +
                     ";policy=" + params.version + ";time_remaining=" + std::to_string(context.time_remaining_ratio) +
                     ";uncertainty=" + std::to_string(context.uncertainty);
    return decision;
}

PolicyChoice choose_policy_from_league(std::span<const LeagueArmResult> arms, const std::size_t min_games,
                                       const double min_gain) {
    if (arms.empty())
        throw std::invalid_argument("リーグ結果が空です");
    if (!std::isfinite(min_gain) || min_gain < 0.0)
        throw std::invalid_argument("min_gain は0以上の有限値である必要があります");

    std::vector<double> rates(arms.size(), 0.0);
    for (std::size_t i = 0; i < arms.size(); ++i) {
        validate_risk_policy_params(arms[i].params);
        const std::size_t games = arms[i].wins + arms[i].draws + arms[i].losses;
        if (i == 0 && games < min_games)
            throw std::invalid_argument("基準の方針の対局数が不足しています");
        if (games == 0)
            continue;
        rates[i] =
            (static_cast<double>(arms[i].wins) + 0.5 * static_cast<double>(arms[i].draws)) / static_cast<double>(games);
    }

    // 対局数が足りない方針は候補から外す。基準（添字0）は必ず対局数を満たす
    std::size_t best = 0;
    for (std::size_t i = 1; i < arms.size(); ++i) {
        const std::size_t games = arms[i].wins + arms[i].draws + arms[i].losses;
        if (games < min_games)
            continue;
        if (rates[i] > rates[best])
            best = i;
    }

    PolicyChoice choice;
    choice.win_rate = rates[best];
    if (best != 0 && rates[best] - rates[0] >= min_gain) {
        choice.index = best;
        choice.adopted = true;
    } else {
        choice.index = 0;
        choice.adopted = false;
        choice.win_rate = rates[0];
    }
    choice.trace = "candidate=" + std::to_string(best) + ";baseline_rate=" + std::to_string(rates[0]) +
                   ";best_rate=" + std::to_string(rates[best]) + ";min_games=" + std::to_string(min_games) +
                   ";min_gain=" + std::to_string(min_gain) + ";adopted=" + (choice.adopted ? "true" : "false");
    return choice;
}

} // namespace kadoka::mahiru
