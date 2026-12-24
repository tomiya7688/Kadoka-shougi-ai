#include "kadoka/search_decision/search_decision_policy.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

namespace kadoka::search_decision {

namespace {

/* 後ろの手順の特徴が1になる手の番号（これ以上の番号は同じ値1になる）。 */
constexpr int kLateMoveIndex = 20;

/* 確率・学習率の上限（1を含む）。 */
constexpr double kMaxRate = 1.0;

/* 肯定の更新量を学習率に掛ける係数。誤った剪定は致命的なので、否定の更新（係数1）より小さくする。 */
constexpr double kConfirmScale = 0.5;

/* 学習前の既定の重み（行動 × 特徴）。Extend・Normal・Reduce・Prune の順。
   既定の重みは手で決めた初期値で、学習データによる値ではない。
   Reduce は後ろの手順（特徴5）が大きいほど、Prune は後ろで浅い時だけ選ばれるように置く。 */
constexpr std::array<FeatureVector, kActionCount> kDefaultWeights{{
    /* Extend: 捕獲・王手・成りで深く読む。 */
    FeatureVector{0.0, 1.0, 0.5, 0.0, 1.0, -0.5, 0.0},
    /* Normal: bias だけを持つ基準の行動。 */
    FeatureVector{1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    /* Reduce: 後ろの手順の静かな手で浅く読む。捕獲・成り・王手は固定規則で禁止される。 */
    FeatureVector{-0.5, -1.0, -1.0, -0.5, -1.0, 2.0, 0.5},
    /* Prune: 初期値では Normal を上回らない（既定では prune_enabled が偽で選ばれない）。 */
    FeatureVector{-3.0, -2.0, -2.0, -2.0, -3.0, 2.5, 1.0},
}};

/* {
  "責務": "[validate_features: 候補手の特徴の範囲を検査する]",
  "処理": "[1: move_index が負なら例外] [2: remaining_depth が負なら例外]",
  "引数": "[features: 候補手の特徴]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外なら invalid_argument]"
} */
void validate_features(const CandidateFeatures& features) {
    if (features.move_index < 0)
        throw std::invalid_argument("move_index は0以上である必要があります");
    if (features.remaining_depth < 0)
        throw std::invalid_argument("remaining_depth は0以上である必要があります");
}

/* {
  "責務": "[validate_config: 方策の設定の範囲を検査する]",
  "処理": "[1: 学習率が0より大きく1以下か調べる] [2: 確信度の下限が0より大きく1以下か調べる] [3: 重みの上限が正か調べる] [4: 剪定の上限が0以上か調べる]",
  "引数": "[config: 方策の設定]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外なら invalid_argument]"
} */
void validate_config(const PolicyConfig& config) {
    if (!(config.learning_rate > 0.0 && config.learning_rate <= kMaxRate))
        throw std::invalid_argument("learning_rate は0より大きく1以下である必要があります");
    if (!(config.min_confidence > 0.0 && config.min_confidence <= kMaxRate))
        throw std::invalid_argument("min_confidence は0より大きく1以下である必要があります");
    if (!(config.weight_limit > 0.0))
        throw std::invalid_argument("weight_limit は正である必要があります");
    if (config.max_prune_refutations < 0)
        throw std::invalid_argument("max_prune_refutations は0以上である必要があります");
}

/* {
  "責務": "[is_forbidden: 固定規則により、行動を選べないかを判定する]",
  "処理": "[1: 剪定は、剪定が無効、誤りが上限に達した時、捕獲・成り・打ち・王手の時に禁止する] [2: 削減は、捕獲・成り・王手の時に禁止する] [3: 延長と通常は禁止しない]",
  "引数": "[action: 行動] [features: 候補手の特徴] [config: 方策の設定] [prune_refutations: 剪定の誤りの回数]",
  "戻り値": "[forbidden: 禁止ならtrue]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool is_forbidden(SearchAction action, const CandidateFeatures& features, const PolicyConfig& config,
                  int prune_refutations) {
    const bool sharp = features.is_capture || features.is_promotion || features.is_drop || features.in_check;
    if (action == SearchAction::Prune) {
        return !config.prune_enabled || prune_refutations >= config.max_prune_refutations || sharp;
    }
    if (action == SearchAction::Reduce) {
        return features.is_capture || features.is_promotion || features.in_check;
    }
    return false;
}

/* {
  "責務": "[clamp_weight: 重みを上限の範囲に収める]",
  "処理": "[1: 値を -limit から limit の範囲に切り詰める]",
  "引数": "[value: 重み] [limit: 重みの絶対値の上限]",
  "戻り値": "[clamped: 切り詰めた重み]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
double clamp_weight(double value, double limit) {
    return std::clamp(value, -limit, limit);
}

} /* anonymous namespace */

/* {
  "責務": "[feature_vector: 候補手の特徴を線形モデルの入力ベクトルにする]",
  "処理": "[1: 入力の範囲を検査する] [2: bias=1、捕獲・成り・打ち・王手を0か1、後ろの手順を move_index/20 を1で頭打ちにした値、浅さを remaining_depth<=1 のとき1にする]",
  "引数": "[features: 候補手の特徴]",
  "戻り値": "[vector: 特徴ベクトル]",
  "副作用": "[なし]",
  "エラー": "[move_index が負、または remaining_depth が負なら invalid_argument]"
} */
FeatureVector feature_vector(const CandidateFeatures& features) {
    validate_features(features);
    const double late = std::min(features.move_index, kLateMoveIndex) / static_cast<double>(kLateMoveIndex);
    return FeatureVector{
        1.0,
        features.is_capture ? 1.0 : 0.0,
        features.is_promotion ? 1.0 : 0.0,
        features.is_drop ? 1.0 : 0.0,
        features.in_check ? 1.0 : 0.0,
        late,
        features.remaining_depth <= 1 ? 1.0 : 0.0,
    };
}

/* {
  "責務": "[action_name: 行動を機械名にする]",
  "処理": "[1: 行動の値を対応する文字列へ変換する]",
  "引数": "[action: 行動]",
  "戻り値": "[name: 機械名（Extend・Normal・Reduce・Prune）]",
  "副作用": "[なし]",
  "エラー": "[範囲外の値は invalid_argument]"
} */
const char* action_name(SearchAction action) {
    switch (action) {
    case SearchAction::Extend:
        return "Extend";
    case SearchAction::Normal:
        return "Normal";
    case SearchAction::Reduce:
        return "Reduce";
    case SearchAction::Prune:
        return "Prune";
    }
    throw std::invalid_argument("行動の値が範囲外です");
}

/* {
  "責務": "[SearchDecisionPolicy: 設定を検査し、学習前の既定の重みで方策を作る]",
  "引数": "[config: 方策の設定]",
  "副作用": "[なし]",
  "エラー": "[設定が範囲外なら invalid_argument]"
} */
SearchDecisionPolicy::SearchDecisionPolicy(PolicyConfig config) : config_(config), weights_(kDefaultWeights) {
    validate_config(config_);
}

/* {
  "責務": "[SearchDecisionPolicy: 設定を検査し、学習済みの重みで方策を作る]",
  "処理": "[1: 設定を検査する] [2: 重みが有限で、絶対値が weight_limit 以下かを調べる] [3: 重みを保持する]",
  "引数": "[config: 方策の設定] [weights: 行動ごとの特徴の重み]",
  "副作用": "[なし]",
  "エラー": "[設定が範囲外、または重みが有限でない・上限を超えるなら invalid_argument]"
} */
SearchDecisionPolicy::SearchDecisionPolicy(PolicyConfig config, const std::array<FeatureVector, kActionCount>& weights)
    : config_(config), weights_(weights) {
    validate_config(config_);
    for (const FeatureVector& row : weights_) {
        for (const double w : row) {
            if (!std::isfinite(w) || std::abs(w) > config_.weight_limit)
                throw std::invalid_argument("重みは有限で、絶対値が weight_limit 以下である必要があります");
        }
    }
}

/* {
  "責務": "[decide: 候補手の特徴から採用する行動と確率を求める]",
  "処理": "[1: 特徴を検査し、線形スコアを求める] [2: 固定規則で禁止される行動を除く（通常は除かない）] [3: 最大値を引いてから softmax で確率にする] [4: 最も確率の高い行動の確率が下限未満なら通常に戻す]",
  "引数": "[features: 候補手の特徴]",
  "戻り値": "[result: 判断の結果]",
  "副作用": "[なし]",
  "エラー": "[特徴が範囲外なら invalid_argument]"
} */
DecisionResult SearchDecisionPolicy::decide(const CandidateFeatures& features) const {
    const FeatureVector x = feature_vector(features);
    std::array<double, kActionCount> logits{};
    std::array<bool, kActionCount> allowed{};
    double max_logit = -std::numeric_limits<double>::infinity();
    for (std::size_t a = 0; a < kActionCount; ++a) {
        const auto action = static_cast<SearchAction>(a);
        allowed[a] = !is_forbidden(action, features, config_, prune_refutations_);
        double score = 0.0;
        for (std::size_t i = 0; i < kFeatureCount; ++i)
            score += weights_[a][i] * x[i];
        logits[a] = score;
        if (allowed[a])
            max_logit = std::max(max_logit, score);
    }

    DecisionResult result{};
    double sum = 0.0;
    for (std::size_t a = 0; a < kActionCount; ++a) {
        if (!allowed[a])
            continue;
        result.probabilities[a] = std::exp(logits[a] - max_logit);
        sum += result.probabilities[a];
    }
    for (double& p : result.probabilities)
        p /= sum;

    std::size_t best = static_cast<std::size_t>(SearchAction::Normal);
    for (std::size_t a = 0; a < kActionCount; ++a) {
        if (result.probabilities[a] > result.probabilities[best])
            best = a;
    }
    result.confidence = result.probabilities[best];
    result.action = static_cast<SearchAction>(best);

    /* 確信度が足りない時は、既定の行動（通常）へ戻す。 */
    if (result.confidence < config_.min_confidence && result.action != SearchAction::Normal) {
        result.action = SearchAction::Normal;
        result.fallback = true;
    }
    return result;
}

/* {
  "責務": "[record_outcome: 行動の後の結果を重みに反映し、誤った剪定の数を数える]",
  "処理": "[1: 特徴を検査する] [2: Normal は更新しない] [3: Refuted なら行動の重みを学習率だけ下げ、通常の重みを同じ量だけ上げる（剪定なら誤りの数を1増やす）] [4: Confirmed なら行動の重みを学習率の半分だけ上げる] [5: 重みを上限内に収める]",
  "引数": "[features: 結果の出た候補手の特徴] [action: 採用した行動] [verdict: 後の結果]",
  "戻り値": "[なし]",
  "副作用": "[重みと剪定の誤りの回数を変える]",
  "エラー": "[特徴が範囲外なら invalid_argument。行動の値が範囲外なら invalid_argument]"
} */
void SearchDecisionPolicy::record_outcome(const CandidateFeatures& features, SearchAction action,
                                          OutcomeVerdict verdict) {
    const FeatureVector x = feature_vector(features);
    const auto a = static_cast<std::size_t>(action);
    if (a >= kActionCount)
        throw std::invalid_argument("行動の値が範囲外です");
    if (action == SearchAction::Normal)
        return;

    const double rate = config_.learning_rate;
    const auto normal = static_cast<std::size_t>(SearchAction::Normal);
    if (verdict == OutcomeVerdict::Refuted) {
        for (std::size_t i = 0; i < kFeatureCount; ++i) {
            weights_[a][i] = clamp_weight(weights_[a][i] - rate * x[i], config_.weight_limit);
            weights_[normal][i] = clamp_weight(weights_[normal][i] + rate * x[i], config_.weight_limit);
        }
        if (action == SearchAction::Prune)
            ++prune_refutations_;
    } else {
        for (std::size_t i = 0; i < kFeatureCount; ++i)
            weights_[a][i] = clamp_weight(weights_[a][i] + kConfirmScale * rate * x[i], config_.weight_limit);
    }
}

/* {
  "責務": "[weights: 行動ごとの現在の重みを返す（検査と試験の参照用）]",
  "戻り値": "[weights: 行動（Extend・Normal・Reduce・Prune の順）ごとの特徴の重み]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
const std::array<FeatureVector, kActionCount>& SearchDecisionPolicy::weights() const noexcept {
    return weights_;
}

/* {
  "責務": "[prune_refutations: 剪定が誤りだった回数を返す]",
  "戻り値": "[count: 剪定の誤りの回数]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
int SearchDecisionPolicy::prune_refutations() const noexcept {
    return prune_refutations_;
}

/* {
  "責務": "[fit_weights: 学習データから、方策の行動ごとの重みを決定的な勾配法で求める]",
  "処理": "[1: 条件を検査し、各データの特徴・禁止される行動・正解を前計算する] [2: 学習前の既定の重みから始める] [3: 各データで、許される行動のソフトマックスと正解との差の勾配を足す] [4: 平均の勾配と L2 正則化で重みを更新し、weight_limit の範囲に収める] [5: 一度も許されなかった行動の重みは既定値のまま残す]",
  "引数": "[samples: 学習データ] [config: 方策の設定] [options: 反復の条件]",
  "戻り値": "[weights: 学習後の行動ごとの特徴の重み]",
  "副作用": "[なし]",
  "エラー": "[学習データが空、特徴が範囲外、正解が禁止される行動、設定や反復の条件が範囲外なら invalid_argument]"
} */
std::array<FeatureVector, kActionCount> fit_weights(const std::vector<TrainingSample>& samples,
                                                    const PolicyConfig& config, const TrainingOptions& options) {
    validate_config(config);
    if (samples.empty())
        throw std::invalid_argument("学習データが空です");
    if (options.epochs < 1)
        throw std::invalid_argument("epochs は1以上である必要があります");
    if (!(options.learning_rate > 0.0 && options.learning_rate <= kMaxRate))
        throw std::invalid_argument("学習率は0より大きく1以下である必要があります");
    if (!(options.l2 >= 0.0))
        throw std::invalid_argument("l2 は0以上である必要があります");

    /* 各データの特徴・許される行動・正解の番号。剪定の誤りは学習前なので0として扱う。 */
    struct Row {
        FeatureVector x{};
        std::array<bool, kActionCount> allowed{};
        std::size_t target = 0;
    };
    std::vector<Row> rows;
    rows.reserve(samples.size());
    std::array<bool, kActionCount> ever_allowed{};
    for (const TrainingSample& sample : samples) {
        Row row;
        row.x = feature_vector(sample.features);
        for (std::size_t a = 0; a < kActionCount; ++a) {
            row.allowed[a] = !is_forbidden(static_cast<SearchAction>(a), sample.features, config, 0);
            ever_allowed[a] = ever_allowed[a] || row.allowed[a];
        }
        row.target = static_cast<std::size_t>(sample.target);
        if (row.target >= kActionCount)
            throw std::invalid_argument("正解の行動の値が範囲外です");
        if (!row.allowed[row.target])
            throw std::invalid_argument("正解の行動が固定規則で禁止されています");
        rows.push_back(row);
    }

    /* 学習前の既定の重みから始める（決定的にするため乱数は使わない）。既定値が上限を超えるなら上限に収める。 */
    std::array<FeatureVector, kActionCount> weights{};
    for (std::size_t a = 0; a < kActionCount; ++a) {
        for (std::size_t i = 0; i < kFeatureCount; ++i)
            weights[a][i] = clamp_weight(kDefaultWeights[a][i], config.weight_limit);
    }
    const double inv_n = 1.0 / static_cast<double>(rows.size());
    for (int epoch = 0; epoch < options.epochs; ++epoch) {
        std::array<FeatureVector, kActionCount> grad{};
        for (const Row& row : rows) {
            /* 許される行動だけで softmax を求める（禁止された行動の勾配は0）。 */
            std::array<double, kActionCount> logits{};
            double max_logit = -std::numeric_limits<double>::infinity();
            for (std::size_t a = 0; a < kActionCount; ++a) {
                if (!row.allowed[a])
                    continue;
                double score = 0.0;
                for (std::size_t i = 0; i < kFeatureCount; ++i)
                    score += weights[a][i] * row.x[i];
                logits[a] = score;
                max_logit = std::max(max_logit, score);
            }
            std::array<double, kActionCount> p{};
            double sum = 0.0;
            for (std::size_t a = 0; a < kActionCount; ++a) {
                if (!row.allowed[a])
                    continue;
                p[a] = std::exp(logits[a] - max_logit);
                sum += p[a];
            }
            for (std::size_t a = 0; a < kActionCount; ++a) {
                if (!row.allowed[a])
                    continue;
                /* 交差エントロピーの勾配は（確率 - 正解なら1、そうでなければ0）× 特徴。 */
                const double diff = p[a] / sum - (a == row.target ? 1.0 : 0.0);
                for (std::size_t i = 0; i < kFeatureCount; ++i)
                    grad[a][i] += diff * row.x[i];
            }
        }
        for (std::size_t a = 0; a < kActionCount; ++a) {
            if (!ever_allowed[a])
                continue;
            for (std::size_t i = 0; i < kFeatureCount; ++i) {
                const double g = grad[a][i] * inv_n + options.l2 * weights[a][i];
                weights[a][i] = clamp_weight(weights[a][i] - options.learning_rate * g, config.weight_limit);
            }
        }
    }
    return weights;
}

} /* namespace kadoka::search_decision */
