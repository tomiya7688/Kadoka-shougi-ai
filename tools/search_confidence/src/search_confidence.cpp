#include "kadoka/search_confidence/search_confidence.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::search_confidence {
namespace {

/* {
  "責務": "[same_move: 2つの指し手が同じ手かを判定する]",
  "処理": "[1: 移動元・移動先・打つ駒・成りの有無を比べる]",
  "引数": "[a: 比べる手] [b: 比べる手]",
  "戻り値": "[same: 同じ手ならtrue]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/* {
  "責務": "[same_optional_move: 空を含む指し手が同じかを判定する]",
  "処理": "[1: 片方だけ空なら異なる] [2: 両方空なら同じ] [3: 両方ある時は same_move で比べる]",
  "引数": "[a: 比べる手（空可）] [b: 比べる手（空可）]",
  "戻り値": "[same: 同じならtrue]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool same_optional_move(const std::optional<shogi::Move>& a, const std::optional<shogi::Move>& b) {
    if (a.has_value() != b.has_value())
        return false;
    return !a.has_value() || same_move(*a, *b);
}

/* {
  "責務": "[saturate: 0以上の値を value / (value + scale) で 0 以上 1 未満に正規化する]",
  "処理": "[1: value と scale を足す] [2: value を割る]",
  "引数": "[value: 0以上の値] [scale: 正の基準値]",
  "戻り値": "[normalized: 正規化した値]",
  "副作用": "[なし]",
  "エラー": "[なし（呼び出し側で範囲を検証する）]"
} */
double saturate(double value, double scale) {
    return value / (value + scale);
}

/* {
  "責務": "[validate_config: 設定の値が仕様の範囲内かを検証する]",
  "処理": "[1: 比較範囲と PV 手数を検査する] [2: 基準値を検査する] [3: 重みを検査し、合計が正であることを確かめる]",
  "引数": "[config: 検証する設定]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外なら std::invalid_argument]"
} */
void validate_config(const SearchConfidenceConfig& config) {
    if (config.window < 2)
        throw std::invalid_argument("search_confidence: window は2以上である必要があります");
    if (config.pv_prefix_length < 1)
        throw std::invalid_argument("search_confidence: pv_prefix_length は1以上である必要があります");
    const double scales[] = {config.margin_scale_cp, config.score_scale_cp, config.depth_scale};
    for (const double scale : scales) {
        if (!std::isfinite(scale) || scale <= 0.0)
            throw std::invalid_argument("search_confidence: 正規化の基準は正の有限値である必要があります");
    }
    const double weights[] = {config.weight_root_margin, config.weight_best_move_stability,
                              config.weight_score_stability, config.weight_pv_stability, config.weight_completed_depth};
    double total = 0.0;
    for (const double weight : weights) {
        if (!std::isfinite(weight) || weight < 0.0)
            throw std::invalid_argument("search_confidence: 重みは0以上の有限値である必要があります");
        total += weight;
    }
    if (total <= 0.0)
        throw std::invalid_argument("search_confidence: 重みの合計は正である必要があります");
}

/* {
  "責務": "[validate_observations: 観測の並びと値が信頼度の計算に使えるかを検証する]",
  "処理": "[1: 空でないことを確かめる] [2: 深さが1以上で昇順かを確かめる] [3: 次点が最善手以下かを確かめる] [4: 最後の観測に最善手があるかを確かめる]",
  "引数": "[observations: 検証する観測の列]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不正なら std::invalid_argument]"
} */
void validate_observations(const std::vector<IterationObservation>& observations) {
    if (observations.empty())
        throw std::invalid_argument("search_confidence: 観測が1件もありません");
    for (std::size_t i = 0; i < observations.size(); ++i) {
        const auto& observation = observations[i];
        if (observation.depth < 1)
            throw std::invalid_argument("search_confidence: 深さは1以上である必要があります");
        if (i > 0 && observation.depth <= observations[i - 1].depth)
            throw std::invalid_argument("search_confidence: 観測の深さは昇順である必要があります");
        if (observation.second_score.has_value() && *observation.second_score > observation.best_score)
            throw std::invalid_argument("search_confidence: 次点の評価値は最善手以下である必要があります");
    }
    if (!observations.back().best_move.has_value())
        throw std::invalid_argument("search_confidence: 最後の観測に最善手がありません（合法手が無い局面）");
}

} /* namespace */

/* {
  "責務": "[score_search_confidence: 深さの昇順の観測から、根の最善手の安定度を信頼度（0から1）にする]",
  "処理": "[1: 設定と観測を検証する] [2: 最後の観測から根の差と完了深さを求める] [3: 直近 window 個の観測から最善手・評価値・PV の安定度を求める] [4: 利用できた成分の重み付き平均を信頼度とする]",
  "引数": "[observations: iteration ごとの観測（深さの昇順、1件以上）] [config: 正規化の基準・範囲・重み]",
  "戻り値": "[result: 成分・信頼度・寄与した成分数]",
  "副作用": "[なし]",
  "エラー": "[設定の値が範囲外、観測が空、深さが1未満か昇順でない、最後の観測の最善手が無い、次点が最善手より高い、利用できる成分の重みの合計が0の時は std::invalid_argument]"
} */
SearchConfidenceResult score_search_confidence(const std::vector<IterationObservation>& observations,
                                               const SearchConfidenceConfig& config) {
    validate_config(config);
    validate_observations(observations);

    const auto& last = observations.back();
    SearchConfidenceComponents components;

    /* 次点が無い時は候補が1つだけなので、迷う余地が無いとして根の差を1とする。 */
    if (last.second_score.has_value()) {
        const long long margin = static_cast<long long>(last.best_score) - static_cast<long long>(*last.second_score);
        components.root_margin = saturate(static_cast<double>(margin), config.margin_scale_cp);
    } else {
        components.root_margin = 1.0;
    }
    components.completed_depth = saturate(static_cast<double>(last.depth), config.depth_scale);

    /* 安定度は直近 window 個の観測の範囲で見る。観測が1件だけの時は変化を見られないので空にする。 */
    const std::size_t count = std::min(config.window, observations.size());
    if (count >= 2) {
        const std::size_t first = observations.size() - count;
        const double pairs = static_cast<double>(count - 1);
        std::size_t changes = 0;
        double total_delta = 0.0;
        for (std::size_t i = first + 1; i < observations.size(); ++i) {
            if (!same_optional_move(observations[i].best_move, observations[i - 1].best_move))
                ++changes;
            total_delta += std::fabs(static_cast<double>(observations[i].best_score) -
                                     static_cast<double>(observations[i - 1].best_score));
        }
        components.best_move_stability = 1.0 - static_cast<double>(changes) / pairs;
        components.score_stability = config.score_scale_cp / (config.score_scale_cp + total_delta / pairs);

        /* PV の一致は直近2件の先頭だけを比べる。最後の PV が空なら読み筋が無いので空にする。 */
        const auto& previous = observations[observations.size() - 2];
        if (!last.pv.empty()) {
            const std::size_t length = std::min(config.pv_prefix_length, last.pv.size());
            std::size_t matches = 0;
            for (std::size_t i = 0; i < length; ++i) {
                if (i < previous.pv.size() && same_move(previous.pv[i], last.pv[i]))
                    ++matches;
            }
            components.pv_stability = static_cast<double>(matches) / static_cast<double>(length);
        }
    }

    /* 利用できた成分だけを、固定の順で重み付き平均する。 */
    const struct {
        const std::optional<double>& value;
        double weight;
    } parts[] = {
        {components.root_margin, config.weight_root_margin},
        {components.best_move_stability, config.weight_best_move_stability},
        {components.score_stability, config.weight_score_stability},
        {components.pv_stability, config.weight_pv_stability},
        {components.completed_depth, config.weight_completed_depth},
    };
    double weighted_sum = 0.0;
    double weight_total = 0.0;
    std::size_t evidence_count = 0;
    for (const auto& part : parts) {
        if (!part.value.has_value())
            continue;
        weighted_sum += part.weight * *part.value;
        weight_total += part.weight;
        ++evidence_count;
    }
    if (weight_total <= 0.0)
        throw std::invalid_argument("search_confidence: 利用できる成分の重みの合計が0です");

    SearchConfidenceResult result;
    result.components = components;
    result.confidence = std::clamp(weighted_sum / weight_total, 0.0, 1.0);
    result.evidence_count = evidence_count;
    return result;
}

} /* namespace kadoka::search_confidence */
