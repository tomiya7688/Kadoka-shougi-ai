#include "kadoka/learned_compute/compute_policy.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using kadoka::learned_compute::ComputeWeights;
using kadoka::learned_compute::kComputeActionCount;
using kadoka::learned_compute::kComputeInputDimension;

/*
{
  "責務": {
    "require_finite": "値が有限であることを確かめ、有限でなければ例外を投げる"
  },
  "処理": [
    "1: 値が有限かを確かめる"
  ],
  "引数": {
    "value": "検査する値",
    "name": "エラーへ含める項目名"
  },
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "InvalidArgument": "値がNaNまたは無限大"
  }
}
*/
void require_finite(const double value, const char* name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(std::string(name) + " must be finite");
}

/*
{
  "責務": {
    "require_range": "値が有限で、閉区間の範囲内であることを確かめる"
  },
  "処理": [
    "1: 値が有限かを確かめる",
    "2: 下限以上かつ上限以下かを確かめる"
  ],
  "引数": {
    "value": "検査する値",
    "lower": "下限（含む）",
    "upper": "上限（含む）",
    "name": "エラーへ含める項目名"
  },
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "InvalidArgument": "値が非有限、または範囲外"
  }
}
*/
void require_range(const double value, const double lower, const double upper, const char* name) {
    /* NaNは比較が偽になるため、範囲内の条件を肯定形で書き、NaNを拒否する。 */
    if (!(std::isfinite(value) && value >= lower && value <= upper))
        throw std::invalid_argument(std::string(name) + " must be within the allowed range");
}

/*
{
  "責務": {
    "scores_of": "1つの入力に対する各選択肢のスコア（重みと入力の内積）を求める"
  },
  "処理": [
    "1: 選択肢ごとに重みの行と入力の内積を求める"
  ],
  "引数": {
    "weights": "線形重み",
    "input": "正規化済みの入力"
  },
  "戻り値": {
    "scores": "宣言順に並んだ選択肢のスコア"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::array<double, kComputeActionCount> scores_of(const ComputeWeights& weights,
                                                  const std::array<double, kComputeInputDimension>& input) {
    std::array<double, kComputeActionCount> scores{};
    for (std::size_t action = 0; action < kComputeActionCount; ++action) {
        double sum = 0.0;
        for (std::size_t j = 0; j < kComputeInputDimension; ++j)
            sum += weights.rows[action][j] * input[j];
        scores[action] = sum;
    }
    return scores;
}

/*
{
  "責務": {
    "softmax": "スコアを確率へ変換する（最大値を引いてから指数を取り、数値的に安定させる）"
  },
  "処理": [
    "1: 最大のスコアを求める",
    "2: 各スコアから最大値を引いて指数を取る",
    "3: 合計で割って確率にする"
  ],
  "引数": {
    "scores": "選択肢ごとのスコア"
  },
  "戻り値": {
    "probabilities": "選択肢ごとの確率（合計は1）"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::array<double, kComputeActionCount> softmax(const std::array<double, kComputeActionCount>& scores) {
    const double largest = *std::max_element(scores.begin(), scores.end());
    std::array<double, kComputeActionCount> probabilities{};
    double total = 0.0;
    for (std::size_t action = 0; action < probabilities.size(); ++action) {
        probabilities[action] = std::exp(scores[action] - largest);
        total += probabilities[action];
    }
    for (double& probability : probabilities)
        probability /= total;
    return probabilities;
}

} /* namespace */

namespace kadoka::learned_compute {

/*
{
  "責務": {
    "to_string": "選択肢を安定した英字の文字列へ変換する"
  },
  "処理": [
    "1: 選択肢に対応する文字列を返す",
    "2: 未知の値はunknownを返す"
  ],
  "引数": {
    "action": "変換する選択肢"
  },
  "戻り値": {
    "text": "英字の名前"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view to_string(const ComputeAction action) noexcept {
    switch (action) {
    case ComputeAction::Stop:
        return "stop";
    case ComputeAction::Deepen:
        return "deepen";
    case ComputeAction::BranchExpand:
        return "branch_expand";
    }
    return "unknown";
}

/*
{
  "責務": {
    "normalize_features": "観測値を検査し、線形モデルへ渡す正規化済みの入力（定数項を含む）を作る"
  },
  "処理": [
    "1: 全項目の有限性と範囲を検査する",
    "2: 期待価値と候補差を v / (v + 100) へ正規化する",
    "3: 残り時間を t / (t + 1000) へ正規化する",
    "4: 確信度変化と局面の難しさはそのまま使う",
    "5: 定数項として1を末尾に加える"
  ],
  "引数": {
    "features": "検査して正規化する観測値"
  },
  "戻り値": {
    "input": "正規化済みの入力"
  },
  "副作用": {},
  "エラー": {
    "InvalidArgument": "値が非有限、または範囲外"
  }
}
*/
std::array<double, kComputeInputDimension> normalize_features(const ComputeFeatures& features) {
    require_range(features.expected_search_value_cp, 0.0, std::numeric_limits<double>::max(),
                  "expected_search_value_cp");
    require_range(features.confidence_change, -1.0, 1.0, "confidence_change");
    require_range(features.candidate_gap_cp, 0.0, std::numeric_limits<double>::max(), "candidate_gap_cp");
    require_range(features.remaining_time_ms, 0.0, std::numeric_limits<double>::max(), "remaining_time_ms");
    require_range(features.position_difficulty, 0.0, 1.0, "position_difficulty");

    const double value = features.expected_search_value_cp;
    const double gap = features.candidate_gap_cp;
    const double time = features.remaining_time_ms;
    return {
        value / (value + kValueHalfScaleCp),
        features.confidence_change,
        gap / (gap + kValueHalfScaleCp),
        time / (time + kTimeHalfScaleMs),
        features.position_difficulty,
        /* 定数項 */
        1.0,
    };
}

/*
{
  "責務": {
    "validate_compute_weights": "重みの全要素が有限かを検査し、違反があれば例外を投げる"
  },
  "処理": [
    "1: 全選択肢の全要素について有限性を確かめる"
  ],
  "引数": {
    "weights": "検査する重み"
  },
  "副作用": {},
  "エラー": {
    "InvalidArgument": "非有限の要素がある"
  }
}
*/
void validate_compute_weights(const ComputeWeights& weights) {
    for (const auto& row : weights.rows)
        for (const double value : row)
            require_finite(value, "weights");
}

/*
{
  "責務": {
    "LearnedComputePolicy()": "初期重みを受け取り、検査して方策を作る"
  },
  "処理": [
    "1: 重みが有限かを検査する",
    "2: 重みを保持する"
  ],
  "引数": {
    "weights": "初期の重み（既定は全0）"
  },
  "副作用": {},
  "エラー": {
    "InvalidArgument": "重みに非有限の要素がある"
  }
}
*/
LearnedComputePolicy::LearnedComputePolicy(ComputeWeights weights) : weights_(weights) {
    validate_compute_weights(weights_);
}

/*
{
  "責務": "decide: 観測値から選択肢の確率を計算し、最も確率の高い選択肢を返す",
  "処理": [
    "1: 観測値を検査して正規化する",
    "2: 選択肢ごとのスコアをsoftmaxで確率にする",
    "3: 宣言順に確率を比べ、初めて最大になった選択肢を選ぶ"
  ],
  "引数": {"features": "現在の観測値"},
  "戻り値": {"decision": "選んだ選択肢と各選択肢の確率"},
  "副作用": {"なし": "重みは変更しない"},
  "エラー": {"InvalidArgument": "観測値が不正"}
}
*/
ComputeDecision LearnedComputePolicy::decide(const ComputeFeatures& features) const {
    const auto input = normalize_features(features);
    const auto probabilities = softmax(scores_of(weights_, input));

    /* 同点は先に現れた選択肢を残すため、厳密な大小比較だけで更新する。 */
    std::size_t best = 0;
    for (std::size_t action = 1; action < probabilities.size(); ++action) {
        if (probabilities[action] > probabilities[best])
            best = action;
    }

    ComputeDecision decision;
    decision.action = static_cast<ComputeAction>(best);
    decision.probabilities = probabilities;
    return decision;
}

/*
{
  "責務": "learn: 観測値・選んだ選択肢・報酬から、方策勾配で重みを1回更新する",
  "処理": [
    "1: 報酬と学習率を検査する",
    "2: 観測値を正規化し、現在の確率を求める",
    "3: 各行を 学習率 × 報酬 × (選んだものなら1、他は0 から確率を引いた値) × 入力 だけ更新する",
    "4: 更新後の重みが有限なら確定する"
  ],
  "引数": {
    "features": "更新に使った観測値",
    "action": "実際に選んだ選択肢",
    "reward": "結果の報酬（有限値）",
    "learning_rate": "学習率（有限かつ正）"
  },
  "副作用": {"weights_": "重みを更新する。例外時は変更しない"},
  "エラー": {
    "InvalidArgument": "観測値・報酬・学習率・選択肢が不正、または更新後の重みが非有限"
  }
}
*/
void LearnedComputePolicy::learn(const ComputeFeatures& features, const ComputeAction action, const double reward,
                                 const double learning_rate) {
    const auto chosen = static_cast<std::size_t>(action);
    if (chosen >= kComputeActionCount)
        throw std::invalid_argument("action is out of range");
    require_finite(reward, "reward");
    if (!std::isfinite(learning_rate) || learning_rate <= 0.0)
        throw std::invalid_argument("learning_rate must be finite and positive");

    const auto input = normalize_features(features);
    const auto probabilities = softmax(scores_of(weights_, input));

    /* 失敗時に重みを残すため、更新は複製に対して行う。 */
    ComputeWeights next = weights_;
    for (std::size_t row = 0; row < kComputeActionCount; ++row) {
        const double indicator = row == chosen ? 1.0 : 0.0;
        const double coefficient = learning_rate * reward * (indicator - probabilities[row]);
        for (std::size_t j = 0; j < kComputeInputDimension; ++j)
            next.rows[row][j] += coefficient * input[j];
    }
    validate_compute_weights(next);
    weights_ = next;
}

} /* namespace kadoka::learned_compute */
