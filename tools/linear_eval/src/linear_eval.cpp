#include "kadoka/linear_eval/linear_eval.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::linear_eval {
namespace {

/* {
  "責務": ["require_finite: 値が有限であることを検査する"],
  "処理": ["1: 値が NaN または無限大なら例外を送出する"],
  "引数": ["value: 検査する値", "message: 失敗時の理由"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["値が有限でなければ invalid_argument"]
} */
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(message);
    }
}

/* {
  "責務": ["require_positive_tau: 温度 tau が正の有限値であることを検査する"],
  "処理": ["1: tau が正の有限値でなければ例外を送出する"],
  "引数": ["tau: 検査する温度"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["tau が正の有限値でなければ invalid_argument"]
} */
void require_positive_tau(const double tau) {
    if (!std::isfinite(tau) || tau <= 0.0) {
        throw std::invalid_argument("tau は正の有限値である必要があります");
    }
}

/* {
  "責務": ["validate_features: 疎特徴の添字の範囲、重複、値の有限性を検査する"],
  "処理": ["1: 添字が重みの個数未満かを確認する 2: 値が有限かを確認する 3: 添字を並べて重複が無いか確認する"],
  "引数": ["features: 検査する疎特徴", "feature_count: 重みの個数"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["添字が範囲外なら out_of_range、重複または値が非有限なら invalid_argument"]
} */
void validate_features(const SparseFeatures& features, const std::size_t feature_count) {
    std::vector<std::uint32_t> indices;
    indices.reserve(features.size());
    for (const SparseFeatureEntry& entry : features) {
        if (static_cast<std::size_t>(entry.index) >= feature_count) {
            throw std::out_of_range("特徴の添字が重みの個数を超えています");
        }
        require_finite(entry.value, "特徴値は有限値である必要があります");
        indices.push_back(entry.index);
    }
    std::sort(indices.begin(), indices.end());
    if (std::adjacent_find(indices.begin(), indices.end()) != indices.end()) {
        throw std::invalid_argument("同じ呼び出し内で特徴の添字が重複しています");
    }
}

/* {
  "責務": ["stable_softplus: 数値的に安定な softplus(d)=log(1+exp(d)) を返す"],
  "処理": ["1: d が正なら d+log1p(exp(-d)) を返す 2: それ以外は log1p(exp(d)) を返す"],
  "引数": ["d: 有限な入力"],
  "戻り値": ["softplus(d)"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
double stable_softplus(const double d) {
    if (d > 0.0) {
        return d + std::log1p(std::exp(-d));
    }
    return std::log1p(std::exp(d));
}

/* {
  "責務": ["stable_sigmoid: 数値的に安定なロジスティック関数 sigmoid(d) を返す"],
  "処理": ["1: d が負なら exp(d)/(1+exp(d)) を返す 2: それ以外は 1/(1+exp(-d)) を返す"],
  "引数": ["d: 有限な入力"],
  "戻り値": ["sigmoid(d)（0以上1以下）"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
double stable_sigmoid(const double d) {
    if (d >= 0.0) {
        return 1.0 / (1.0 + std::exp(-d));
    }
    const double e = std::exp(d);
    return e / (1.0 + e);
}

/* {
  "責務": ["pairwise_difference: 教師手と代替手の評価値差を温度で割った d=(V(a)-V(a*))/tau を求める"],
  "処理": ["1: 差を求める 2: tau で割る 3: 結果が有限であることを確認する"],
  "引数": ["teacher_value: V(a*)", "alternative_value: V(a)", "tau: 正の温度"],
  "戻り値": ["有限な d"],
  "副作用": ["なし"],
  "エラー": ["結果が有限でなければ invalid_argument"]
} */
double pairwise_difference(const double teacher_value, const double alternative_value, const double tau) {
    require_finite(teacher_value, "教師手の評価値は有限値である必要があります");
    require_finite(alternative_value, "代替手の評価値は有限値である必要があります");
    require_positive_tau(tau);
    const double d = (alternative_value - teacher_value) / tau;
    require_finite(d, "評価値差が大きすぎて計算できません");
    return d;
}

} /* namespace */

LinearEvaluator::LinearEvaluator(const std::size_t feature_count) : weights_(feature_count, 0.0) {}

LinearEvaluator::LinearEvaluator(std::vector<double> weights) : weights_(std::move(weights)) {
    for (const double weight : weights_) {
        require_finite(weight, "重みは有限値である必要があります");
    }
}

std::size_t LinearEvaluator::feature_count() const noexcept {
    return weights_.size();
}

const std::vector<double>& LinearEvaluator::weights() const noexcept {
    return weights_;
}

double LinearEvaluator::evaluate(const SparseFeatures& features) const {
    validate_features(features, weights_.size());
    double total = 0.0;
    for (const SparseFeatureEntry& entry : features) {
        total += weights_[entry.index] * entry.value;
    }
    return total;
}

void LinearEvaluator::add_to_weights(const std::vector<double>& delta) {
    if (delta.size() != weights_.size()) {
        throw std::invalid_argument("増分の個数が重みの個数と一致しません");
    }
    for (const double value : delta) {
        require_finite(value, "増分は有限値である必要があります");
    }
    for (std::size_t i = 0; i < weights_.size(); ++i) {
        weights_[i] += delta[i];
    }
}

IncrementalLinearScore::IncrementalLinearScore(const LinearEvaluator& evaluator)
    : evaluator_(&evaluator), state_(evaluator.feature_count(), 0.0), score_(0.0) {}

void IncrementalLinearScore::add(const SparseFeatures& features) {
    validate_features(features, state_.size());
    const std::vector<double>& weights = evaluator_->weights();
    for (const SparseFeatureEntry& entry : features) {
        state_[entry.index] += entry.value;
        score_ += weights[entry.index] * entry.value;
    }
}

void IncrementalLinearScore::remove(const SparseFeatures& features) {
    validate_features(features, state_.size());
    const std::vector<double>& weights = evaluator_->weights();
    for (const SparseFeatureEntry& entry : features) {
        state_[entry.index] -= entry.value;
        score_ -= weights[entry.index] * entry.value;
    }
}

double IncrementalLinearScore::score() const noexcept {
    return score_;
}

double IncrementalLinearScore::full_recompute() const {
    const std::vector<double>& weights = evaluator_->weights();
    double total = 0.0;
    for (std::size_t i = 0; i < state_.size(); ++i) {
        total += weights[i] * state_[i];
    }
    return total;
}

void IncrementalLinearScore::recompute() {
    score_ = full_recompute();
}

double pairwise_softplus_loss(const double teacher_value, const double alternative_value, const double tau) {
    return stable_softplus(pairwise_difference(teacher_value, alternative_value, tau));
}

double accumulate_pairwise_gradient(const LinearEvaluator& evaluator, const SparseFeatures& teacher_features,
                                    const SparseFeatures& alternative_features, const double tau,
                                    std::vector<double>& gradient) {
    if (gradient.size() != evaluator.feature_count()) {
        throw std::invalid_argument("勾配の個数が重みの個数と一致しません");
    }
    validate_features(teacher_features, evaluator.feature_count());
    validate_features(alternative_features, evaluator.feature_count());
    const double teacher_value = evaluator.evaluate(teacher_features);
    const double alternative_value = evaluator.evaluate(alternative_features);
    const double d = pairwise_difference(teacher_value, alternative_value, tau);
    /* 損失 softplus(d) の d に関する微分は sigmoid(d)。d は (V(a)-V(a*))/tau なので、重みの微分は sigmoid(d)/tau × (phi(a)-phi(a*)) になる。 */
    const double scale = stable_sigmoid(d) / tau;
    for (const SparseFeatureEntry& entry : alternative_features) {
        gradient[entry.index] += scale * entry.value;
    }
    for (const SparseFeatureEntry& entry : teacher_features) {
        gradient[entry.index] -= scale * entry.value;
    }
    return stable_softplus(d);
}

double add_l2_regularization(const LinearEvaluator& evaluator, const double lambda, std::vector<double>& gradient) {
    if (!std::isfinite(lambda) || lambda < 0.0) {
        throw std::invalid_argument("lambda は0以上の有限値である必要があります");
    }
    if (gradient.size() != evaluator.feature_count()) {
        throw std::invalid_argument("勾配の個数が重みの個数と一致しません");
    }
    const std::vector<double>& weights = evaluator.weights();
    double squared_norm = 0.0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        gradient[i] += lambda * weights[i];
        squared_norm += weights[i] * weights[i];
    }
    return lambda * 0.5 * squared_norm;
}

std::vector<double> train_fixed_pairs(LinearEvaluator& evaluator, const std::vector<PairwiseTrainingPair>& pairs,
                                      const FixedPairTrainingConfig& config) {
    require_positive_tau(config.tau);
    require_finite(config.learning_rate, "学習率は有限値である必要があります");
    if (config.learning_rate <= 0.0) {
        throw std::invalid_argument("学習率は正である必要があります");
    }
    if (!std::isfinite(config.lambda) || config.lambda < 0.0) {
        throw std::invalid_argument("lambda は0以上の有限値である必要があります");
    }
    if (pairs.empty()) {
        throw std::invalid_argument("学習する組が空です");
    }

    /* 目的値は平均損失 + lambda*R(w)。勾配も同じ目的値の微分にするため、データ項だけを組の数で割り、L2 項は割らずに加える。 */
    const double inverse_count = 1.0 / static_cast<double>(pairs.size());
    std::vector<double> objectives;
    objectives.reserve(config.epochs);
    for (std::size_t epoch = 0; epoch < config.epochs; ++epoch) {
        std::vector<double> gradient(evaluator.feature_count(), 0.0);
        double total_loss = 0.0;
        for (const PairwiseTrainingPair& pair : pairs) {
            total_loss += accumulate_pairwise_gradient(evaluator, pair.teacher, pair.alternative, config.tau, gradient);
        }
        for (double& value : gradient) {
            value *= inverse_count;
        }
        const double penalty = add_l2_regularization(evaluator, config.lambda, gradient);
        objectives.push_back(total_loss * inverse_count + penalty);

        std::vector<double> delta(gradient.size(), 0.0);
        for (std::size_t i = 0; i < gradient.size(); ++i) {
            delta[i] = -config.learning_rate * gradient[i];
        }
        evaluator.add_to_weights(delta);
    }
    return objectives;
}

} /* namespace kadoka::linear_eval */
