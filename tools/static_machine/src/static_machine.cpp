#include "kadoka/static_machine/static_machine.hpp"

#include <cmath>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace kadoka::static_machine {
namespace {

/*
{
  "責務": { "require_non_negative_finite": "値が0以上の有限値であることを確かめる" },
  "処理": ["値が有限かつ0以上か調べる", "不正ならエラーを送出する"],
  "引数": {
    "value": "検査する値",
    "message": "不正時のエラー文"
  },
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "不正なとき" }
}
*/
void require_non_negative_finite(const double value, const char* message) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(message);
}

/*
{
  "責務": { "validate_features": "局面の特徴量の全成分が使える値かを確かめる" },
  "処理": ["各成分を0以上の有限値として検査する"],
  "引数": { "features": "検査する特徴量" },
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "不正な成分があるとき" }
}
*/
void validate_features(const BoardFeatures& features) {
    require_non_negative_finite(features.piece_placement, "piece_placement must be finite and non-negative");
    require_non_negative_finite(features.material, "material must be finite and non-negative");
    require_non_negative_finite(features.control_map, "control_map must be finite and non-negative");
    require_non_negative_finite(features.mobility, "mobility must be finite and non-negative");
}

/*
{
  "責務": { "validate_weights": "重みの全成分が使える値かを確かめる" },
  "処理": ["各重みを0以上の有限値として検査する"],
  "引数": { "weights": "検査する重み" },
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "不正な重みがあるとき" }
}
*/
void validate_weights(const StaticWeights& weights) {
    require_non_negative_finite(weights.piece_placement, "piece_placement weight must be finite and non-negative");
    require_non_negative_finite(weights.material, "material weight must be finite and non-negative");
    require_non_negative_finite(weights.control_map, "control_map weight must be finite and non-negative");
    require_non_negative_finite(weights.mobility, "mobility weight must be finite and non-negative");
}

} // namespace

BoardDelta board_delta(const BoardFeatures& before, const BoardFeatures& after) {
    validate_features(before);
    validate_features(after);
    /* 方向を問わず大きく変わることを嫌うため、差の絶対値を取る。 */
    BoardDelta delta;
    delta.piece_placement = std::fabs(after.piece_placement - before.piece_placement);
    delta.material = std::fabs(after.material - before.material);
    delta.control_map = std::fabs(after.control_map - before.control_map);
    delta.mobility = std::fabs(after.mobility - before.mobility);
    return delta;
}

double static_footprint(const BoardDelta& delta, const StaticWeights& weights) {
    validate_weights(weights);
    return weights.piece_placement * delta.piece_placement + weights.material * delta.material +
           weights.control_map * delta.control_map + weights.mobility * delta.mobility;
}

std::optional<StaticSelection> select_static_move(const BoardFeatures& before,
                                                  std::span<const StaticCandidate> candidates,
                                                  const StaticWeights& weights) {
    validate_weights(weights);
    validate_features(before);
    if (candidates.empty())
        return std::nullopt;

    std::optional<StaticSelection> best;
    /* 比較キー: (StaticFootprint, 駒配置の変化量, move_key, 位置) の辞書順で最小を選ぶ。 */
    std::tuple<double, double, std::string, std::size_t> best_key;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const auto& candidate = candidates[index];
        const BoardDelta delta = board_delta(before, candidate.after);
        const double footprint = static_footprint(delta, weights);
        const auto key = std::make_tuple(footprint, delta.piece_placement, candidate.move_key, index);
        if (!best.has_value() || key < best_key) {
            best = StaticSelection{index, footprint};
            best_key = key;
        }
    }
    return best;
}

void CumulativeFootprint::add(const double footprint) {
    require_non_negative_finite(footprint, "footprint must be finite and non-negative");
    total_ += footprint;
    ++plies_;
}

double CumulativeFootprint::total() const noexcept {
    return total_;
}

std::size_t CumulativeFootprint::plies() const noexcept {
    return plies_;
}

std::optional<double> forced_change(const BoardFeatures& before, std::span<const StaticCandidate> candidates,
                                    const StaticWeights& weights) {
    /* 強制変化量は、最小の StaticFootprint と同じ値になる。 */
    const auto selected = select_static_move(before, candidates, weights);
    if (!selected.has_value())
        return std::nullopt;
    return selected->footprint;
}

std::optional<StaticSelection> select_strength_guarded_static_move(const BoardFeatures& before,
                                                                   std::span<const EvaluatedStaticCandidate> candidates,
                                                                   const double epsilon, const StaticWeights& weights) {
    require_non_negative_finite(epsilon, "epsilon must be finite and non-negative");
    validate_weights(weights);
    validate_features(before);
    if (candidates.empty())
        return std::nullopt;

    double best_eval = candidates.front().eval;
    for (const auto& evaluated : candidates) {
        if (!std::isfinite(evaluated.eval))
            throw std::invalid_argument("eval must be finite");
        if (evaluated.eval > best_eval)
            best_eval = evaluated.eval;
    }

    /* 絞り込み後も元の候補列の順序を保つため、位置の対応表を作る。 */
    std::vector<StaticCandidate> guarded;
    std::vector<std::size_t> original_index;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        if (candidates[index].eval >= best_eval - epsilon) {
            guarded.push_back(candidates[index].candidate);
            original_index.push_back(index);
        }
    }

    const auto selected = select_static_move(before, guarded, weights);
    if (!selected.has_value())
        return std::nullopt;
    return StaticSelection{original_index[selected->index], selected->footprint};
}

std::size_t count_low_delta_moves(const BoardFeatures& before, std::span<const StaticCandidate> candidates,
                                  const double threshold, const StaticWeights& weights) {
    require_non_negative_finite(threshold, "threshold must be finite and non-negative");
    validate_weights(weights);
    validate_features(before);
    std::size_t count = 0;
    for (const auto& candidate : candidates) {
        const BoardDelta delta = board_delta(before, candidate.after);
        if (static_footprint(delta, weights) <= threshold)
            ++count;
    }
    return count;
}

/*
{
  "責務": { "expected_total_delta": "SelfDelta + gamma * ExpectedOpponentReplyDelta を求める" },
  "引数": { "delta": "自分と相手応手の変化量", "gamma": "相手応手の重み" },
  "戻り値": { "total": "合計値" },
  "エラー": { "std::invalid_argument": "gamma または変化量が不正なとき" }
}
*/
double expected_total_delta(const OpponentInducedDelta& delta, const double gamma) {
    require_non_negative_finite(gamma, "gamma must be finite and non-negative");
    require_non_negative_finite(delta.self_delta, "self_delta must be finite and non-negative");
    require_non_negative_finite(delta.opponent_reply_delta, "opponent_reply_delta must be finite and non-negative");
    return delta.self_delta + gamma * delta.opponent_reply_delta;
}

/*
{
  "責務": { "tag_transition": "StaticFootprint を low・middle・high の区分へ写す" },
  "引数": {
    "footprint": "1手の StaticFootprint",
    "low_threshold": "低遷移の上限",
    "high_threshold": "高遷移の下限"
  },
  "戻り値": { "tag": "区分" },
  "エラー": { "std::invalid_argument": "閾値の順序または値が不正なとき" }
}
*/
TransitionTag tag_transition(const double footprint, const double low_threshold, const double high_threshold) {
    require_non_negative_finite(footprint, "footprint must be finite and non-negative");
    require_non_negative_finite(low_threshold, "low_threshold must be finite and non-negative");
    require_non_negative_finite(high_threshold, "high_threshold must be finite and non-negative");
    if (low_threshold > high_threshold)
        throw std::invalid_argument("low_threshold must not exceed high_threshold");
    if (footprint <= low_threshold)
        return TransitionTag::low;
    if (footprint > high_threshold)
        return TransitionTag::high;
    return TransitionTag::middle;
}

} // namespace kadoka::static_machine
