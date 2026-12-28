#pragma once

/* {
  "責務": "[小さな MLP の評価（NNUE 型と比べる対照。手番側の視点の 2520 特徴を密なベクトルにし、隠れ層1つ（ReLU）と線形の出力1つで評価する）を提供する]",
  "依存": "[alpha_beta_search.hpp（Evaluator の境界）] [feature_accumulator.hpp（特徴の収集と kFeatureCount）] [kadoka_shogi_core（局面の型）]"
} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <memory>
#include <vector>

namespace kadoka::alpha_beta {

/* {
  "責務": "[MlpWeights: 小さな MLP の重み（特徴→隠れ層→出力）を float32 で保持する]",
  "フィールド": "[hidden_: 隠れ層の幅] [input_: 特徴×隠れ層の重み（行優先、kFeatureCount × hidden）] [input_bias_: 隠れ層のバイアス] [output_: 出力層の重み（hidden 個）] [output_bias_: 出力のバイアス]",
  "補足": "[重みは外から渡す。既定値は持たない（学習は別の作業で行う。依存: #211）。量子化はしない]"
} */
class MlpWeights final {
  public:
    /* {
  "責務": "[コンストラクタ: 重みの大きさと有限性を検査して保持する]",
  "処理": "[1: 隠れ層の幅が 0 でないか確かめる] [2: 各表の大きさを確かめる] [3: 全要素が有限か確かめる] [4: 保持する]",
  "引数": "[hidden: 隠れ層の幅] [input: 特徴×隠れ層の重み（kFeatureCount × hidden）] [input_bias: 隠れ層のバイアス（hidden 個）] [output: 出力層の重み（hidden 個）] [output_bias: 出力のバイアス]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[hidden が 0、大きさが合わない、または NaN や無限大を含む場合は invalid_argument]"
} */
    MlpWeights(std::size_t hidden, std::vector<float> input, std::vector<float> input_bias, std::vector<float> output,
               float output_bias);

    /* {
  "責務": "[hidden: 隠れ層の幅を返す]",
  "引数": "[なし]",
  "戻り値": "[hidden: 隠れ層の幅]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] std::size_t hidden() const noexcept {
        return hidden_;
    }

    /* {
  "責務": "[input: 特徴×隠れ層の重み表を返す]",
  "引数": "[なし]",
  "戻り値": "[input: 行優先の重み表（kFeatureCount × hidden）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] const std::vector<float>& input() const noexcept {
        return input_;
    }

    /* {
  "責務": "[input_bias: 隠れ層のバイアスを返す]",
  "引数": "[なし]",
  "戻り値": "[input_bias: 隠れ層のバイアス（hidden 個）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] const std::vector<float>& input_bias() const noexcept {
        return input_bias_;
    }

    /* {
  "責務": "[output: 出力層の重みを返す]",
  "引数": "[なし]",
  "戻り値": "[output: 出力層の重み（hidden 個）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] const std::vector<float>& output() const noexcept {
        return output_;
    }

    /* {
  "責務": "[output_bias: 出力のバイアスを返す]",
  "引数": "[なし]",
  "戻り値": "[output_bias: 出力のバイアス]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] float output_bias() const noexcept {
        return output_bias_;
    }

  private:
    std::size_t hidden_;
    std::vector<float> input_;
    std::vector<float> input_bias_;
    std::vector<float> output_;
    float output_bias_;
};

/* {
  "責務": "[SmallMlpEvaluator: 小さな MLP で局面を全再計算して評価する（NNUE 型と比べる対照の評価関数）]",
  "フィールド": "[weights_: 重み（共有して保持する）]",
  "補足": "[評価の出力は整数の評価値にして ±kLearnedScoreLimit に丸める。差分更新はしない（毎回全再計算、CPU の1スレッド）]"
} */
class SmallMlpEvaluator final : public Evaluator {
  public:
    /* {
  "責務": "[コンストラクタ: 重みを保持する]",
  "引数": "[weights: 重み（null は不可）]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[weights が null なら invalid_argument]"
} */
    explicit SmallMlpEvaluator(std::shared_ptr<const MlpWeights> weights);

    /* {
  "責務": "[evaluate: 手番側の特徴を密なベクトルにして MLP で評価し、整数の評価値を返す]",
  "処理": "[1: 手番側の有効な特徴を集めて 0/1 の密なベクトルにする] [2: 隠れ層を計算し ReLU をかける] [3: 出力を計算して最も近い整数にし ±kLearnedScoreLimit に丸める]",
  "引数": "[position: 評価する局面（変更しない）]",
  "戻り値": "[score: 手番側の視点の評価値（±kLearnedScoreLimit 以内）]",
  "副作用": "[なし]",
  "エラー": "[持ち駒が18枚を超える場合は invalid_argument。出力が有限でなくなった場合は runtime_error]"
} */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    std::shared_ptr<const MlpWeights> weights_;
};

} /* namespace kadoka::alpha_beta */
