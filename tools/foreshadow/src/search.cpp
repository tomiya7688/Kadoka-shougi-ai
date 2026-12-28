#include "kadoka/foreshadow/search.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace kadoka::foreshadow {

/*
{
  "責務": { "evaluate_robust": "応手ごとのスコアを集約する" },
  "処理": [ "1: 応手ごとに score_move を呼ぶ", "2: 平均・最小・最大・正の割合を求める", "3: 集約方法に従ってスコアを決める" ],
  "引数": { "responses": "記録", "strength_gap": "差", "scoring": "設定", "unsoundness_weight": "重み", "robust": "集約の設定" },
  "戻り値": { "robust": "集約結果" },
  "エラー": "空や値域外は std::invalid_argument"
}
*/
RobustForeshadow evaluate_robust(std::span<const MoveCreditTrace> responses, const double strength_gap,
                                 const ForeshadowConfig& scoring, const double unsoundness_weight,
                                 const RobustConfig& robust) {
    if (responses.empty() || !(robust.worst_weight >= 0.0 && robust.worst_weight <= 1.0) ||
        !(robust.min_robust_rate >= 0.0 && robust.min_robust_rate <= 1.0)) {
        throw std::invalid_argument("invalid responses or robust config");
    }
    RobustForeshadow out;
    double total = 0.0;
    double best = 0.0;
    std::size_t positive = 0;
    for (std::size_t i = 0; i < responses.size(); ++i) {
        ForeshadowBreakdown breakdown = score_move(responses[i], strength_gap, scoring, unsoundness_weight);
        const double score = breakdown.foreshadow_score;
        total += score;
        positive += breakdown.delayed_contribution > 0.0 ? 1U : 0U;
        best = i == 0 ? score : std::max(best, score);
        if (i == 0 || score < out.worst_score) {
            out.worst_score = score;
            out.representative = std::move(breakdown);
        }
    }
    const double count = static_cast<double>(responses.size());
    out.mean_score = total / count;
    out.robust_rate = static_cast<double>(positive) / count;
    out.opponent_dependent = out.robust_rate < robust.min_robust_rate;
    out.score = robust.mode == RobustMode::trap
                    ? best
                    : (1.0 - robust.worst_weight) * out.mean_score + robust.worst_weight * out.worst_score;
    return out;
}

/*
{
  "責務": { "foreshadow_search": "選択的に深く読み、頑健な伏線スコアが最大の手を返す" },
  "処理": [
    "1: 取消・終局・空候補を判定する",
    "2: 全候補の最善評価から下限を決め、残りを優先度順に並べる",
    "3: 予算内で解析する。公式の集約では相手依存の手を頑健な手より後にする",
    "4: 解析した手が無ければ最善評価の手を返す"
  ],
  "引数": { "request": "入力", "port": "接続口", "predictor": "予測器", "cancelled": "取消の確認" },
  "戻り値": { "result": "出力" },
  "エラー": "不正な値は std::invalid_argument"
}
*/
SearchResult foreshadow_search(const SearchRequest& request, SearchPort& port, const ForeshadowPredictor* predictor,
                               const std::function<bool()>& cancelled) {
    (void)delay_preference(1, request.scoring);
    SearchResult result;
    result.seed = request.seed;
    result.version = request.version;
    if (cancelled && cancelled()) {
        result.stop_reason = StopReason::cancelled;
        return result;
    }
    if (port.is_terminal(request.position)) {
        result.stop_reason = StopReason::terminal_position;
        return result;
    }
    const std::vector<SearchCandidate> candidates = port.candidates(request.position);
    if (candidates.empty()) {
        result.stop_reason = StopReason::no_candidates;
        return result;
    }

    std::size_t strongest = 0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (!std::isfinite(candidates[i].strong_eval) || candidates[i].move_id.empty()) {
            throw std::invalid_argument("invalid search candidate");
        }
        if (candidates[i].strong_eval > candidates[strongest].strong_eval) {
            strongest = i;
        }
    }
    const double best_eval = candidates[strongest].strong_eval;
    const bool has_floor = request.preset != ForeshadowPreset::pure;
    const double epsilon = request.preset == ForeshadowPreset::near_equal ? request.scoring.near_equal_epsilon
                                                                          : request.scoring.sound_epsilon;
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        CandidateTrace trace;
        trace.move_id = candidates[i].move_id;
        trace.excluded_by_floor = has_floor && candidates[i].strong_eval < best_eval - epsilon;
        if (predictor != nullptr) {
            trace.priority = predictor->priority(candidates[i].features);
        }
        if (!trace.excluded_by_floor) {
            order.push_back(i);
        }
        result.candidates.push_back(std::move(trace));
    }
    std::stable_sort(order.begin(), order.end(), [&](const std::size_t a, const std::size_t b) {
        return result.candidates[a].priority > result.candidates[b].priority;
    });

    const double weight = has_floor ? request.scoring.unsoundness_weight : 0.0;
    std::optional<std::size_t> chosen;
    // 相手依存でないことを優先し、次にスコア、最後に入力順で比べる。trap は相手依存を区別しない。
    const auto rank = [&](const std::size_t i) {
        const RobustForeshadow& robust = *result.candidates[i].robust;
        const bool preferred = request.robust.mode == RobustMode::trap || !robust.opponent_dependent;
        return std::make_pair(preferred, robust.score);
    };
    for (const std::size_t i : order) {
        if (cancelled && cancelled()) {
            result.stop_reason = StopReason::cancelled;
            break;
        }
        if (result.analyzed >= request.analysis_budget) {
            result.stop_reason = StopReason::budget_exhausted;
            break;
        }
        ++result.analyzed;
        const std::vector<MoveCreditTrace> responses =
            port.analyze(request.position, candidates[i].move_id, request.seed);
        if (responses.empty()) {
            continue;
        }
        result.candidates[i].robust =
            evaluate_robust(responses, best_eval - candidates[i].strong_eval, request.scoring, weight, request.robust);
        if (!chosen.has_value() || rank(i) > rank(*chosen) || (rank(i) == rank(*chosen) && i < *chosen)) {
            chosen = i;
        }
    }
    result.fallback_to_strong = !chosen.has_value();
    result.move_id = candidates[chosen.value_or(strongest)].move_id;
    return result;
}

/*
{
  "責務": { "pure_references": "参照実装の一覧を返す" },
  "戻り値": { "references": "6件" }
}
*/
std::span<const PureReference> pure_references() {
    static constexpr std::array<PureReference, 6> references{{
        {"pure_delayed_credit_v1", "遅延寄与だけ"},
        {"pure_foreshadow_score_v1", "安全下限なしの伏線スコア"},
        {"pure_counterfactual_move_credit_v1", "実際と反事実の価値差"},
        {"pure_future_event_predictor_v1", "遅延区間ごとの回収確率"},
        {"pure_foreshadow_search_v1", "安全下限なし・予測器なしの探索"},
        {"pure_robust_foreshadow_v1", "最小の応手の伏線スコア"},
    }};
    return references;
}

/*
{ "責務": { "pure_delayed_credit_v1": "遅延寄与を返す" }, "引数": { "trace": "記録", "config": "設定" }, "戻り値": { "credit": "遅延寄与" } }
*/
double pure_delayed_credit_v1(const MoveCreditTrace& trace, const ForeshadowConfig& config) {
    return score_move(trace, 0.0, config, 0.0).delayed_contribution;
}

/*
{ "責務": { "pure_foreshadow_score_v1": "伏線スコアを返す" }, "引数": { "trace": "記録", "config": "設定" }, "戻り値": { "score": "伏線スコア" } }
*/
double pure_foreshadow_score_v1(const MoveCreditTrace& trace, const ForeshadowConfig& config) {
    return score_move(trace, 0.0, config, 0.0).foreshadow_score;
}

/*
{ "責務": { "pure_counterfactual_move_credit_v1": "因果の差を返す" }, "引数": { "observation": "比較" }, "戻り値": { "credit": "差" }, "エラー": "非有限は std::invalid_argument" }
*/
double pure_counterfactual_move_credit_v1(const CounterfactualObservation& observation) {
    const double credit = observation.actual_value - observation.counterfactual_value;
    if (!std::isfinite(credit)) {
        throw std::invalid_argument("counterfactual values must be finite");
    }
    return credit;
}

/*
{ "責務": { "pure_future_event_predictor_v1": "payoff 曲線を返す" }, "引数": { "predictor": "予測器", "features": "特徴" }, "戻り値": { "probabilities": "確率" } }
*/
std::vector<double> pure_future_event_predictor_v1(const ForeshadowPredictor& predictor,
                                                   std::span<const double> features) {
    return predictor.predict(features);
}

/*
{ "責務": { "pure_foreshadow_search_v1": "安全下限なしで探索する" }, "引数": { "request": "入力", "port": "接続口" }, "戻り値": { "result": "出力" } }
*/
SearchResult pure_foreshadow_search_v1(SearchRequest request, SearchPort& port) {
    request.preset = ForeshadowPreset::pure;
    request.version = "pure_foreshadow_search_v1";
    return foreshadow_search(request, port, nullptr);
}

/*
{ "責務": { "pure_robust_foreshadow_v1": "最小の応手を使う頑健スコアを返す" }, "引数": { "responses": "記録", "config": "設定" }, "戻り値": { "robust": "集約結果" } }
*/
RobustForeshadow pure_robust_foreshadow_v1(std::span<const MoveCreditTrace> responses, const ForeshadowConfig& config) {
    RobustConfig robust;
    robust.worst_weight = 1.0;
    return evaluate_robust(responses, 0.0, config, 0.0, robust);
}

} // namespace kadoka::foreshadow
