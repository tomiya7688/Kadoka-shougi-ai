#include "kadoka/foreshadow/foreshadow.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::foreshadow {

namespace {

/*
{
  "責務": { "require_finite": "値が有限であることを確認し、違えば例外にする" },
  "引数": { "value": "確認する値", "name": "エラー文に出す名前" },
  "エラー": "値が非有限なら std::invalid_argument"
}
*/
void require_finite(const double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " must be finite");
    }
}

/*
{
  "責務": { "require_unit_interval": "重要度など、0以上1以下の有限値であることを確認する" },
  "引数": { "value": "確認する値", "name": "エラー文に出す名前" },
  "エラー": "範囲外または非有限なら std::invalid_argument"
}
*/
void require_unit_interval(const double value, const char* name) {
    require_finite(value, name);
    if (value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " must be in [0, 1]");
    }
}

/*
{
  "責務": { "validate_config": "伏線評価の設定の値域を検査する" },
  "処理": [
    "1: 遅延の下限は1以上、上限は下限以上にする",
    "2: 重み・幅は有限で0以上にする",
    "3: 標本数の下限は1以上にする"
  ],
  "引数": { "config": "検査する設定" },
  "戻り値": { "ok": "検査を通れば何も返さない" },
  "エラー": "値域外なら std::invalid_argument"
}
*/
void validate_config(const ForeshadowConfig& config) {
    if (config.min_delay < 1 || config.max_delay < config.min_delay) {
        throw std::invalid_argument("delay window must satisfy 1 <= min_delay <= max_delay");
    }
    require_finite(config.immediate_lambda, "immediate_lambda");
    require_finite(config.unsoundness_weight, "unsoundness_weight");
    require_finite(config.sound_epsilon, "sound_epsilon");
    require_finite(config.near_equal_epsilon, "near_equal_epsilon");
    if (config.immediate_lambda < 0.0 || config.unsoundness_weight < 0.0 || config.sound_epsilon < 0.0 ||
        config.near_equal_epsilon < 0.0) {
        throw std::invalid_argument("weights and epsilons must be >= 0");
    }
    if (config.min_samples < 1) {
        throw std::invalid_argument("min_samples must be >= 1");
    }
}

/*
{
  "責務": { "validate_trace": "着手の記録の値域と、事象が着手より後であることを検査する" },
  "処理": [
    "1: 着手識別子が空でないことを確認する",
    "2: 即効果が有限であることを確認する",
    "3: 各比較について事象の手数が着手より後で、重要度と価値が値域内かを確認する"
  ],
  "引数": { "trace": "検査する着手の記録" },
  "戻り値": { "ok": "検査を通れば何も返さない" },
  "エラー": "値域外なら std::invalid_argument"
}
*/
void validate_trace(const MoveCreditTrace& trace) {
    if (trace.move_id.empty()) {
        throw std::invalid_argument("move_id must not be empty");
    }
    require_finite(trace.immediate_effect, "immediate_effect");
    for (const CounterfactualObservation& observation : trace.observations) {
        if (observation.event.ply <= trace.ply) {
            throw std::invalid_argument("future event must come after the move");
        }
        require_unit_interval(observation.event.importance, "importance");
        require_finite(observation.actual_value, "actual_value");
        require_finite(observation.counterfactual_value, "counterfactual_value");
    }
}

/*
{
  "責務": { "best_strong_eval": "候補の強い評価値の最大を求め、各候補の評価と着手の記録を検査する" },
  "処理": [
    "1: 各候補の評価値が有限で、着手の記録が値域内かを確認する",
    "2: 評価値の最大を返す"
  ],
  "引数": { "candidates": "候補手の評価の一覧（空でないこと）" },
  "戻り値": { "best": "候補の強い評価値の最大" },
  "副作用": {},
  "エラー": "候補が空、または値域外・非有限なら std::invalid_argument",
  "補足": [ "select_foreshadow_move と build_foreshadow_graph が同じ最善評価を使うために共有する" ]
}
*/
double best_strong_eval(std::span<const CandidateEvaluation> candidates) {
    if (candidates.empty()) {
        throw std::invalid_argument("candidates must not be empty");
    }
    double best_eval = candidates.front().strong_eval;
    for (const CandidateEvaluation& candidate : candidates) {
        require_finite(candidate.strong_eval, "strong_eval");
        validate_trace(candidate.trace);
        best_eval = std::max(best_eval, candidate.strong_eval);
    }
    return best_eval;
}

/*
{
  "責務": { "floor_epsilon": "プリセットに応じた安全下限の幅を返す。near_equal は near_equal_epsilon、それ以外は sound_epsilon を使う" },
  "引数": {
    "preset": "研究用プリセット",
    "config": "伏線評価の設定（検査済みであること）"
  },
  "戻り値": { "epsilon": "下限の幅（評価値と同じ単位）" },
  "副作用": {},
  "エラー": "なし",
  "補足": [ "pure は下限を使わないため、呼び出し側は has_floor で判定してこの値を無視する" ]
}
*/
double floor_epsilon(const ForeshadowPreset preset, const ForeshadowConfig& config) {
    return preset == ForeshadowPreset::near_equal ? config.near_equal_epsilon : config.sound_epsilon;
}

} // namespace

/*
{
  "責務": { "delay_preference": "着手から事象までの遅延に対する係数を返す" },
  "処理": [
    "1: 設定の値域を検査する",
    "2: 遅延が0なら例外にする",
    "3: 区間の外なら0、内側なら (遅延 - 下限 + 1) / (上限 - 下限 + 1) を返す"
  ],
  "引数": {
    "delay": "事象の手数から着手の手数を引いた遅延（1以上）",
    "config": "遅延の区間を含む伏線評価の設定"
  },
  "戻り値": { "coefficient": "0以上1以下の遅延の係数。区間の内側で遅いほど大きい" },
  "副作用": {},
  "エラー": "遅延が0、または設定の値域外なら std::invalid_argument",
  "補足": [ "上限を超えた遅延は価値を0にする" ]
}
*/
double delay_preference(const std::size_t delay, const ForeshadowConfig& config) {
    validate_config(config);
    if (delay == 0) {
        throw std::invalid_argument("delay must be >= 1");
    }
    if (delay < config.min_delay || delay > config.max_delay) {
        return 0.0;
    }
    const double numerator = static_cast<double>(delay - config.min_delay + 1);
    const double denominator = static_cast<double>(config.max_delay - config.min_delay + 1);
    return numerator / denominator;
}

/*
{
  "責務": { "score_move": "1手の伏線スコアと内訳を、遅延寄与・即効性の罰則・安全性の罰則から計算する" },
  "処理": [
    "1: 設定と記録と強さの差の値域を検査する",
    "2: 標本数が足りない比較を除き、因果と遅延の係数の積を遅延寄与に足す",
    "3: 最大の反事実因果、最早・最大の寄与の手数を記録する",
    "4: 正の即効果に即効性の罰則を掛け、遅延寄与から引く",
    "5: 強さの差に重みを掛けた安全性の罰則を伏線スコアから引く"
  ],
  "引数": {
    "trace": "1手の反事実の記録",
    "strength_gap": "最善評価との差（0以上）",
    "config": "伏線評価の設定",
    "unsoundness_weight": "安全性の罰則の重み（0以上）"
  },
  "戻り値": { "breakdown": "伏線スコアと各内訳。採用した反事実がなければ反事実の因果は 0" },
  "副作用": {},
  "エラー": "値域外や非有限の入力なら std::invalid_argument",
  "補足": [ "すべての採用比較の因果が負なら、反事実の最大因果は負の最大値になる" ]
}
*/
ForeshadowBreakdown score_move(const MoveCreditTrace& trace, const double strength_gap, const ForeshadowConfig& config,
                               const double unsoundness_weight) {
    validate_config(config);
    validate_trace(trace);
    require_finite(strength_gap, "strength_gap");
    require_finite(unsoundness_weight, "unsoundness_weight");
    if (strength_gap < 0.0 || unsoundness_weight < 0.0) {
        throw std::invalid_argument("strength_gap and unsoundness_weight must be >= 0");
    }

    ForeshadowBreakdown breakdown;
    breakdown.move_id = trace.move_id;

    // 正の寄与の中で最も早い手数と、寄与が最大の手数を記録する。
    double best_contribution = 0.0;
    // 反事実の最大因果は最初の採用比較で初期化し、すべて負なら負の最大値を残す。
    bool has_credit = false;
    for (const CounterfactualObservation& observation : trace.observations) {
        if (observation.samples < config.min_samples) {
            ++breakdown.rejected_observations;
            continue;
        }
        const double credit = observation.actual_value - observation.counterfactual_value;
        breakdown.counterfactual_gap =
            has_credit ? std::max(breakdown.counterfactual_gap, credit) : credit; // #371 最初の寄与で初期化する
        has_credit = true;
        const std::size_t delay = observation.event.ply - trace.ply;
        const double contribution = observation.event.importance * credit * delay_preference(delay, config);
        breakdown.delayed_contribution += contribution;
        if (contribution > 0.0) {
            if (!breakdown.first_effective_ply.has_value() || observation.event.ply < *breakdown.first_effective_ply) {
                breakdown.first_effective_ply = observation.event.ply;
            }
            if (contribution > best_contribution) {
                best_contribution = contribution;
                breakdown.peak_effective_ply = observation.event.ply;
            }
        }
    }

    // 即効性は正の即効果だけに罰則を掛け、遅延寄与とは別の値として残す。
    breakdown.immediate_penalty = config.immediate_lambda * std::max(0.0, trace.immediate_effect);
    breakdown.foreshadowness = breakdown.delayed_contribution - breakdown.immediate_penalty;
    breakdown.unsoundness_penalty = unsoundness_weight * strength_gap;
    breakdown.foreshadow_score = breakdown.foreshadowness - breakdown.unsoundness_penalty;
    return breakdown;
}

/*
{
  "責務": { "select_foreshadow_move": "安全下限の内側の候補から、伏線スコアが最大の手を選ぶ" },
  "処理": [
    "1: 設定と候補の値域を検査し、最善の強さの評価を求める",
    "2: プリセットに応じた下限の幅と罰則の重みを決める",
    "3: 下限の外の候補を除外件数に数える",
    "4: 残りの候補の伏線スコアを求め、最大のものを選ぶ。同点は先の候補を残す"
  ],
  "引数": {
    "candidates": "候補の強さの評価と着手の記録の列（空でないこと）",
    "preset": "pure・sound・near_equal のいずれかの選択方針",
    "config": "伏線評価の設定"
  },
  "戻り値": { "selection": "選んだ手と内訳、下限で除外した件数、候補が見つかったかどうか" },
  "副作用": {},
  "エラー": "候補が空、または値域外や非有限の入力なら std::invalid_argument",
  "補足": [ "pure は安全下限を持たず、罰則の重みも 0 にする" ]
}
*/
ForeshadowSelection select_foreshadow_move(std::span<const CandidateEvaluation> candidates,
                                           const ForeshadowPreset preset, const ForeshadowConfig& config) {
    validate_config(config);
    const double best_eval = best_strong_eval(candidates);

    // pure は安全下限を持たず、罰則の重みも 0 にする。sound と near_equal は下限の幅で候補を絞る。
    const bool has_floor = preset != ForeshadowPreset::pure;
    const double epsilon = floor_epsilon(preset, config);
    const double weight = has_floor ? config.unsoundness_weight : 0.0;
    const double threshold = best_eval - epsilon;

    ForeshadowSelection selection;
    bool has_chosen = false;
    for (const CandidateEvaluation& candidate : candidates) {
        if (has_floor && candidate.strong_eval < threshold) {
            ++selection.excluded_by_floor;
            continue;
        }
        ForeshadowBreakdown breakdown = score_move(candidate.trace, best_eval - candidate.strong_eval, config, weight);
        if (!has_chosen || breakdown.foreshadow_score > selection.chosen.foreshadow_score) {
            selection.chosen = std::move(breakdown);
            has_chosen = true;
        }
    }
    selection.found = has_chosen;
    return selection;
}

/*
{
  "責務": { "build_foreshadow_graph": "安全下限の内側の候補から、手と将来事象への辺・各手の伏線スコアを作る" },
  "処理": [
    "1: 設定と候補の値域を検査し、最善の強い評価値を求める",
    "2: select_foreshadow_move と同じ規則で安全下限を決め、下限の外の候補を除外件数に数える",
    "3: 残った候補ごとに score_move の内訳を作る",
    "4: 標本数が min_samples 以上で遅延の係数が正の比較を辺にする。重みは importance * 因果 * 係数"
  ],
  "引数": {
    "candidates": "候補手の評価の一覧（空でないこと）",
    "preset": "研究用プリセット",
    "config": "伏線評価の設定"
  },
  "戻り値": { "graph": "辺と各手の内訳、下限で除外した件数" },
  "副作用": {},
  "エラー": "候補が空、または値域外や非有限の入力、設定が不正な時は std::invalid_argument",
  "補足": [
    "閾値は既存の設定だけを使う。遅延区間は delay_preference が 0 の比較を除くことで効き、標本数は min_samples、下限は sound_epsilon / near_equal_epsilon",
    "正の重みの辺を有効な辺とする。0 は辺として残すが、寄与を生まない"
  ]
}
*/
ForeshadowGraph build_foreshadow_graph(std::span<const CandidateEvaluation> candidates, const ForeshadowPreset preset,
                                       const ForeshadowConfig& config) {
    validate_config(config);
    const double best_eval = best_strong_eval(candidates);

    const bool has_floor = preset != ForeshadowPreset::pure;
    const double epsilon = floor_epsilon(preset, config);
    const double weight = has_floor ? config.unsoundness_weight : 0.0;
    const double threshold = best_eval - epsilon;

    ForeshadowGraph graph;
    for (const CandidateEvaluation& candidate : candidates) {
        if (has_floor && candidate.strong_eval < threshold) {
            ++graph.excluded_by_floor;
            continue;
        }
        const MoveCreditTrace& trace = candidate.trace;
        graph.moves.push_back(score_move(trace, best_eval - candidate.strong_eval, config, weight));
        for (const CounterfactualObservation& observation : trace.observations) {
            if (observation.samples < config.min_samples) {
                continue;
            }
            const std::size_t delay = observation.event.ply - trace.ply;
            const double coefficient = delay_preference(delay, config);
            if (coefficient <= 0.0) {
                continue;
            }
            ForeshadowEdge edge;
            edge.move_id = trace.move_id;
            edge.move_ply = trace.ply;
            edge.event = observation.event;
            edge.causal_credit = observation.actual_value - observation.counterfactual_value;
            edge.delay_coefficient = coefficient;
            edge.weight = observation.event.importance * edge.causal_credit * coefficient;
            graph.edges.push_back(std::move(edge));
        }
    }
    return graph;
}

} // namespace kadoka::foreshadow
