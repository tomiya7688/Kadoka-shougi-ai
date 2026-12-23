#include "kadoka/nnue/incremental_linear_eval.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace kadoka::nnue {

namespace {

/*
{
  "責務": "重みの特徴量が空でなく、特徴量数が uint32 の範囲に収まることを確かめる",
  "引数": { "weights": "確かめる線形評価の重み" },
  "処理": ["特徴量が空なら例外を送出する", "特徴量数が uint32 の最大を超えるなら例外を送出する"],
  "副作用": ["なし"],
  "エラー": ["std::invalid_argument を送出する"]
}
*/
void require_valid_weights(const LinearEvalWeights& weights) {
    if (weights.feature_weights.empty()) {
        throw std::invalid_argument("線形評価の特徴量が空です");
    }
    if (weights.feature_weights.size() > static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()) + 1) {
        throw std::invalid_argument("線形評価の特徴量数が uint32 の範囲を超えています");
    }
}

/*
{
  "責務": "評価値（定数項を含む int64 の値）が int32 の範囲に収まるかを確かめ、収まれば int32 にして返す",
  "引数": { "value": "確かめる評価値" },
  "戻り値": "int32 に収まれば評価値。超えれば std::nullopt",
  "処理": ["int32 の最小値と最大値の範囲を調べる"],
  "副作用": ["なし"]
}
*/
std::optional<std::int32_t> to_output(std::int64_t value) {
    if (value < std::numeric_limits<std::int32_t>::min() || value > std::numeric_limits<std::int32_t>::max()) {
        return std::nullopt;
    }
    return static_cast<std::int32_t>(value);
}

/*
{
  "責務": "特徴量番号の列が範囲内で重複が無いことを確かめる",
  "引数": { "features": "確かめる特徴量番号の列", "feature_count": "特徴量の総数" },
  "戻り値": "UpdateStatus。問題が無ければ Ok",
  "処理": ["各番号が特徴量の総数未満かを調べる", "並べ替えた写しで隣り合う重複を調べる"],
  "副作用": ["なし"]
}
*/
UpdateStatus check_list(const std::vector<std::uint32_t>& features, std::size_t feature_count) {
    for (std::uint32_t feature : features) {
        if (static_cast<std::size_t>(feature) >= feature_count) {
            return UpdateStatus::FeatureOutOfRange;
        }
    }
    std::vector<std::uint32_t> sorted = features;
    std::sort(sorted.begin(), sorted.end());
    if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) {
        return UpdateStatus::DuplicateFeature;
    }
    return UpdateStatus::Ok;
}

} // namespace

IncrementalLinearEval::IncrementalLinearEval(LinearEvalWeights weights) : weights_(std::move(weights)) {
    require_valid_weights(weights_);
    active_.assign(weights_.feature_weights.size(), false);
}

UpdateStatus IncrementalLinearEval::reset(const std::vector<std::uint32_t>& features) {
    const UpdateStatus status = check_list(features, weights_.feature_weights.size());
    if (status != UpdateStatus::Ok) {
        return status;
    }
    std::fill(active_.begin(), active_.end(), false);
    sum_ = 0;
    active_count_ = 0;
    for (std::uint32_t feature : features) {
        active_[feature] = true;
        sum_ += weights_.feature_weights[feature];
        ++active_count_;
    }
    return UpdateStatus::Ok;
}

UpdateStatus IncrementalLinearEval::add(std::uint32_t feature) {
    if (static_cast<std::size_t>(feature) >= weights_.feature_weights.size()) {
        return UpdateStatus::FeatureOutOfRange;
    }
    if (active_[feature]) {
        return UpdateStatus::AlreadyActive;
    }
    active_[feature] = true;
    sum_ += weights_.feature_weights[feature];
    ++active_count_;
    return UpdateStatus::Ok;
}

UpdateStatus IncrementalLinearEval::remove(std::uint32_t feature) {
    if (static_cast<std::size_t>(feature) >= weights_.feature_weights.size()) {
        return UpdateStatus::FeatureOutOfRange;
    }
    if (!active_[feature]) {
        return UpdateStatus::NotActive;
    }
    active_[feature] = false;
    sum_ -= weights_.feature_weights[feature];
    --active_count_;
    return UpdateStatus::Ok;
}

UpdateStatus IncrementalLinearEval::apply(const FeatureDelta& delta) {
    // 1. 削除側の番号を、範囲・有効性・重複の順に確かめる。
    const std::size_t count = weights_.feature_weights.size();
    const UpdateStatus removed_check = check_list(delta.removed, count);
    if (removed_check != UpdateStatus::Ok) {
        return removed_check;
    }
    for (std::uint32_t feature : delta.removed) {
        if (!active_[feature]) {
            return UpdateStatus::NotActive;
        }
    }
    // 2. 追加側の番号を、範囲・重複の順に確かめる。既に有効な番号は削除後も有効なので拒否する。
    const UpdateStatus added_check = check_list(delta.added, count);
    if (added_check != UpdateStatus::Ok) {
        return added_check;
    }
    for (std::uint32_t feature : delta.added) {
        if (active_[feature]) {
            return UpdateStatus::AlreadyActive;
        }
    }
    // 3. 検査を通った差分だけを適用する。ここから先は失敗しない。
    for (std::uint32_t feature : delta.removed) {
        active_[feature] = false;
        sum_ -= weights_.feature_weights[feature];
        --active_count_;
    }
    for (std::uint32_t feature : delta.added) {
        active_[feature] = true;
        sum_ += weights_.feature_weights[feature];
        ++active_count_;
    }
    return UpdateStatus::Ok;
}

std::optional<std::int32_t> IncrementalLinearEval::evaluate() const {
    return to_output(sum_ + static_cast<std::int64_t>(weights_.bias));
}

std::int64_t IncrementalLinearEval::raw_sum() const {
    return sum_;
}

std::vector<std::uint32_t> IncrementalLinearEval::active_features() const {
    std::vector<std::uint32_t> result;
    result.reserve(active_count_);
    for (std::size_t i = 0; i < active_.size(); ++i) {
        if (active_[i]) {
            result.push_back(static_cast<std::uint32_t>(i));
        }
    }
    return result;
}

std::size_t IncrementalLinearEval::feature_count() const {
    return weights_.feature_weights.size();
}

std::optional<std::int32_t> evaluate_full(const LinearEvalWeights& weights,
                                          const std::vector<std::uint32_t>& features) {
    require_valid_weights(weights);
    if (check_list(features, weights.feature_weights.size()) != UpdateStatus::Ok) {
        return std::nullopt;
    }
    std::int64_t sum = 0;
    for (std::uint32_t feature : features) {
        sum += weights.feature_weights[feature];
    }
    return to_output(sum + static_cast<std::int64_t>(weights.bias));
}

VerifyResult verify_incremental(const LinearEvalWeights& weights, const std::vector<std::uint32_t>& initial,
                                const std::vector<FeatureDelta>& deltas) {
    IncrementalLinearEval evaluator(weights);
    VerifyResult result;
    const UpdateStatus initial_status = evaluator.reset(initial);
    if (initial_status != UpdateStatus::Ok) {
        result.matches = false;
        result.failed_step = 0;
        result.status = initial_status;
        return result;
    }
    // 差分を1つずつ適用し、各段で全計算と比べる。
    for (std::size_t step = 0; step < deltas.size(); ++step) {
        const FeatureDelta& delta = deltas[step];
        const UpdateStatus status = evaluator.apply(delta);
        if (status != UpdateStatus::Ok) {
            result.matches = false;
            result.failed_step = step;
            result.status = status;
            return result;
        }
        const std::vector<std::uint32_t> active = evaluator.active_features();
        if (evaluator.evaluate() != evaluate_full(weights, active)) {
            result.matches = false;
            result.failed_step = step;
            result.status = UpdateStatus::Mismatch;
            return result;
        }
    }
    return result;
}

} // namespace kadoka::nnue
