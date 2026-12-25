#include "kadoka/linear_eval/linear_eval.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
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

namespace {

/* {
  "責務": ["to_search_interval: 探索値を真の値が入る閉区間へ変換する（下界は上側へ、上界は下側へ無限に開く）"],
  "処理": ["1: 値が有限か検査する 2: Exact は [v,v]、Lower は [v,+inf]、Upper は [-inf,v] を返す"],
  "引数": ["search_value: 変換する探索値"],
  "戻り値": ["区間の下端と上端の組"],
  "副作用": ["なし"],
  "エラー": ["値が非有限なら invalid_argument"],
  "補足": ["無限端は比較のみに使い、学習の数値計算には使わない"]
} */
std::pair<double, double> to_search_interval(const SearchValue& search_value) {
    require_finite(search_value.value, "探索値は有限値である必要があります");
    constexpr double infinity = std::numeric_limits<double>::infinity();
    switch (search_value.bound) {
    case BoundKind::Exact:
        return {search_value.value, search_value.value};
    case BoundKind::Lower:
        return {search_value.value, infinity};
    case BoundKind::Upper:
        return {-infinity, search_value.value};
    }
    throw std::invalid_argument("未知の境界種別です");
}

} /* namespace */

/* {
  "責務": ["judge_search_order: 教師手と代替手の探索値の境界種別から、真の値の大小が確定するかを判定する"],
  "処理": ["1: 両値を区間へ変換する（有限性を検査） 2: 教師の区間下端が代替の区間上端より大きければ TeacherHigher 3: 代替の区間下端が教師の区間上端より大きければ AlternativeHigher 4: それ以外は Undecided"],
  "引数": ["teacher: 教師手の探索値", "alternative: 代替手の探索値"],
  "戻り値": ["大小判定の結果"],
  "副作用": ["なし"],
  "エラー": ["探索値が非有限なら invalid_argument"],
  "補足": ["同点の正確値同士は Undecided になる。判定は厳密な不等号のみを用いる"]
} */
SearchOrderJudgement judge_search_order(const SearchValue& teacher, const SearchValue& alternative) {
    const auto [teacher_low, teacher_high] = to_search_interval(teacher);
    const auto [alternative_low, alternative_high] = to_search_interval(alternative);
    if (teacher_low > alternative_high) {
        return SearchOrderJudgement::TeacherHigher;
    }
    if (alternative_low > teacher_high) {
        return SearchOrderJudgement::AlternativeHigher;
    }
    return SearchOrderJudgement::Undecided;
}

/* {
  "責務": ["collect_teacher_pairs: 1局面の教師手と代替手の PV 末端から、教師手が真に高いと確定した組だけを学習対象として集める"],
  "処理": ["1: 教師手が合法で PV 末端を持つか検査し、満たさなければ理由を返す 2: 代替手ごとに合法性と PV 末端の有無を検査する 3: judge_search_order で大小を判定する 4: TeacherHigher の組だけを pairs へ入れ、それ以外は理由を records へ記録する"],
  "引数": ["teacher: 教師手の合法性と PV 末端", "alternatives: 教師手以外の比較対象の代替手一覧（教師手を含めない。呼び出し側の規約）"],
  "戻り値": ["採否の結果（学習の組と記録）"],
  "副作用": ["なし"],
  "エラー": ["判定に使う探索値が非有限なら invalid_argument（教師手が使えない場合と、代替手が不合法または末端が無い場合は判定しない）"],
  "補足": ["代替手が教師手より真に高い場合は学習に使わず記録する（教師手が実際に悪い可能性のため）。同点や境界の重なりは保留する。既定の採用規則は Issue #439 の仕様未確定部分のため、pilot で再検討する"]
} */
CollectionResult collect_teacher_pairs(const LeafCandidate& teacher, const std::vector<LeafCandidate>& alternatives) {
    CollectionResult result;
    // 教師手が使えない場合は局面全体を除外し、代替手の比較は行わない。
    if (!teacher.legal) {
        result.teacher_outcome = CollectionOutcome::TeacherIllegal;
        return result;
    }
    if (!teacher.leaf.has_value()) {
        result.teacher_outcome = CollectionOutcome::TeacherLeafMissing;
        return result;
    }

    result.records.reserve(alternatives.size());
    for (std::size_t i = 0; i < alternatives.size(); ++i) {
        const LeafCandidate& alternative = alternatives[i];
        // 代替手の不合法と末端の欠損は、比較せずに記録する。
        if (!alternative.legal) {
            result.records.push_back({i, CollectionOutcome::AlternativeIllegal});
            continue;
        }
        if (!alternative.leaf.has_value()) {
            result.records.push_back({i, CollectionOutcome::AlternativeLeafMissing});
            continue;
        }

        switch (judge_search_order(teacher.leaf->search_value, alternative.leaf->search_value)) {
        case SearchOrderJudgement::TeacherHigher:
            // 教師手が真に高い組だけを学習に使う。
            result.pairs.push_back({teacher.leaf->features, alternative.leaf->features});
            result.records.push_back({i, CollectionOutcome::Used});
            break;
        case SearchOrderJudgement::AlternativeHigher:
            result.records.push_back({i, CollectionOutcome::AlternativeHigher});
            break;
        case SearchOrderJudgement::Undecided:
            result.records.push_back({i, CollectionOutcome::Undecided});
            break;
        }
    }
    return result;
}

} /* namespace kadoka::linear_eval */
