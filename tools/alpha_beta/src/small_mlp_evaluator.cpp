#include "kadoka/alpha_beta/small_mlp_evaluator.hpp"

#include "kadoka/alpha_beta/feature_accumulator.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace kadoka::alpha_beta {

/* {
  "責務": "[MlpWeights::コンストラクタ: 重みの大きさと有限性を検査して保持する]",
  "処理": "[1: 隠れ層の幅が 0 でないか確かめる] [2: 各表の大きさを確かめる] [3: 全要素が有限か確かめる] [4: 保持する]",
  "引数": "[hidden: 隠れ層の幅] [input: 特徴×隠れ層の重み] [input_bias: 隠れ層のバイアス] [output: 出力層の重み] [output_bias: 出力のバイアス]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[hidden が 0、大きさが合わない、または NaN や無限大を含む場合は invalid_argument]"
} */
MlpWeights::MlpWeights(std::size_t hidden, std::vector<float> input, std::vector<float> input_bias,
                       std::vector<float> output, float output_bias)
    : hidden_(hidden), input_(std::move(input)), input_bias_(std::move(input_bias)), output_(std::move(output)),
      output_bias_(output_bias) {
    if (hidden_ == 0)
        throw std::invalid_argument("hidden width must be positive");
    if (input_.size() != kFeatureCount * hidden_)
        throw std::invalid_argument("input weight table must be kFeatureCount x hidden");
    if (input_bias_.size() != hidden_ || output_.size() != hidden_)
        throw std::invalid_argument("bias and output widths must equal hidden");
    const auto all_finite = [](const std::vector<float>& values) {
        return std::all_of(values.begin(), values.end(), [](float v) { return std::isfinite(v); });
    };
    if (!all_finite(input_) || !all_finite(input_bias_) || !all_finite(output_) || !std::isfinite(output_bias_))
        throw std::invalid_argument("MLP weights must be finite");
}

/* {
  "責務": "[SmallMlpEvaluator::コンストラクタ: 重みを保持する]",
  "処理": "[1: null でないか確かめる] [2: 保持する]",
  "引数": "[weights: 重み]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[weights が null なら invalid_argument]"
} */
SmallMlpEvaluator::SmallMlpEvaluator(std::shared_ptr<const MlpWeights> weights) : weights_(std::move(weights)) {
    if (!weights_)
        throw std::invalid_argument("weights must not be null");
}

/* {
  "責務": "[SmallMlpEvaluator::evaluate: 手番側の特徴を密なベクトルにして MLP で評価し、整数の評価値を返す]",
  "処理": "[1: 手番側の有効な特徴を集めて 0/1 の密なベクトルにする] [2: バイアスから始めて、値が 1 の特徴の行を足す（0 の行は 0 を足すので省く）] [3: ReLU をかける] [4: 出力を計算し、有限か確かめる] [5: ±kLearnedScoreLimit に丸めて最も近い整数にする]",
  "引数": "[position: 評価する局面（変更しない）]",
  "戻り値": "[score: 手番側の視点の評価値（±kLearnedScoreLimit 以内）]",
  "副作用": "[なし]",
  "エラー": "[持ち駒が18枚を超える場合は invalid_argument。出力が有限でなくなった場合は runtime_error]"
} */
int SmallMlpEvaluator::evaluate(const shogi::Position& position) const {
    std::vector<std::size_t> active;
    collect_active_features(position, position.side_to_move(), active);
    std::vector<float> x(kFeatureCount, 0.0f);
    for (const std::size_t feature : active)
        x[feature] = 1.0f;

    const std::size_t hidden = weights_->hidden();
    const std::vector<float>& input = weights_->input();
    std::vector<float> h = weights_->input_bias();
    for (std::size_t i = 0; i < kFeatureCount; ++i) {
        if (x[i] == 0.0f)
            continue;
        const float* row = &input[i * hidden];
        for (std::size_t j = 0; j < hidden; ++j)
            h[j] += row[j];
    }

    float y = weights_->output_bias();
    const std::vector<float>& output = weights_->output();
    for (std::size_t j = 0; j < hidden; ++j) {
        const float activated = std::max(h[j], 0.0f);
        y += output[j] * activated;
    }
    if (!std::isfinite(y))
        throw std::runtime_error("MLP output is not finite");

    const float limit = static_cast<float>(kLearnedScoreLimit);
    y = std::clamp(y, -limit, limit);
    return static_cast<int>(std::lround(static_cast<double>(y)));
}

} /* namespace kadoka::alpha_beta */
