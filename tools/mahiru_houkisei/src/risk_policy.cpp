#include "kadoka/mahiru/risk_policy.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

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

double wilson_lower_bound(const std::size_t wins, const std::size_t draws, const std::size_t losses) {
    const std::size_t games = wins + draws + losses;
    if (games == 0)
        throw std::invalid_argument("対局数が0です");
    const double n = static_cast<double>(games);
    const double p = (static_cast<double>(wins) + 0.5 * static_cast<double>(draws)) / n;
    // 95% 信頼区間の z 値
    constexpr double z = 1.96;
    const double z2 = z * z;
    const double center = p + z2 / (2.0 * n);
    const double margin = z * std::sqrt(p * (1.0 - p) / n + z2 / (4.0 * n * n));
    const double lower = (center - margin) / (1.0 + z2 / n);
    return std::clamp(lower, 0.0, 1.0);
}

std::vector<RiskPolicyParams> make_policy_candidates(const RiskPolicyParams& base, const PolicyStep& step) {
    validate_risk_policy_params(base);
    if (!(step.boundary > 0.0) || !(step.tail_weight > 0.0) || !(step.tail_alpha > 0.0))
        throw std::invalid_argument("刻み幅は正の有限値である必要があります");
    if (!std::isfinite(step.boundary) || !std::isfinite(step.tail_weight) || !std::isfinite(step.tail_alpha))
        throw std::invalid_argument("刻み幅は正の有限値である必要があります");

    std::vector<RiskPolicyParams> out;
    // 1つの数値だけを動かした候補を加え、仕様の範囲外になるものは作らない
    const auto add = [&out, &base](const RiskPolicyParams& candidate) {
        try {
            validate_risk_policy_params(candidate);
        } catch (const std::invalid_argument&) {
            return;
        }
        RiskPolicyParams c = candidate;
        c.version = base.version + ".c" + std::to_string(out.size() + 1);
        out.push_back(c);
    };
    for (const double sign : {1.0, -1.0}) {
        RiskPolicyParams c = base;
        c.winning_advantage = base.winning_advantage + sign * step.boundary;
        add(c);
    }
    for (const double sign : {1.0, -1.0}) {
        RiskPolicyParams c = base;
        c.losing_advantage = base.losing_advantage + sign * step.boundary;
        add(c);
    }
    for (const double sign : {1.0, -1.0}) {
        RiskPolicyParams c = base;
        c.tail_weight = base.tail_weight + sign * step.tail_weight;
        add(c);
    }
    for (const double sign : {1.0, -1.0}) {
        RiskPolicyParams c = base;
        c.tail_alpha = base.tail_alpha + sign * step.tail_alpha;
        add(c);
    }
    return out;
}

PolicyChoice tune_policy_from_league(const RiskPolicyParams& base, std::span<const LeagueArmResult> candidates,
                                     const std::size_t min_games, const double lower_bound_threshold) {
    validate_risk_policy_params(base);
    if (candidates.empty())
        throw std::invalid_argument("候補のリーグ結果が空です");
    if (!std::isfinite(lower_bound_threshold) || lower_bound_threshold < 0.0 || lower_bound_threshold >= 1.0)
        throw std::invalid_argument("lower_bound_threshold は [0, 1) の有限値である必要があります");

    // 対局数が足りない候補は外し、残りで Wilson 下限が最大のものを選ぶ（同点は添字の小さい方）
    constexpr std::size_t kNone = static_cast<std::size_t>(-1);
    std::size_t best = kNone;
    double best_lower = 0.0;
    double best_rate = 0.0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        validate_risk_policy_params(candidates[i].params);
        const std::size_t w = candidates[i].wins;
        const std::size_t d = candidates[i].draws;
        const std::size_t l = candidates[i].losses;
        const std::size_t games = w + d + l;
        if (games == 0 || games < min_games)
            continue;
        const double lower = wilson_lower_bound(w, d, l);
        if (best == kNone || lower > best_lower) {
            best = i;
            best_lower = lower;
            best_rate = (static_cast<double>(w) + 0.5 * static_cast<double>(d)) / static_cast<double>(games);
        }
    }

    PolicyChoice choice;
    choice.params = base;
    if (best != kNone && best_lower > lower_bound_threshold) {
        choice.adopted = true;
        choice.params = candidates[best].params;
    }
    choice.index = best == kNone ? 0 : best;
    choice.win_rate = best == kNone ? 0.0 : best_rate;
    choice.lower_bound = best == kNone ? 0.0 : best_lower;
    choice.trace = "candidate=" + (best == kNone ? std::string("none") : std::to_string(best)) +
                   ";lower_bound=" + std::to_string(choice.lower_bound) +
                   ";threshold=" + std::to_string(lower_bound_threshold) + ";min_games=" + std::to_string(min_games) +
                   ";adopted=" + (choice.adopted ? "true" : "false") + ";version=" + choice.params.version;
    return choice;
}

} // namespace kadoka::mahiru
