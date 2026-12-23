#pragma once

// {
//   責務: [学習型の評価関数（Population Forecast）。局面の特徴から k 手先の自軍・相手の個体数と、増加・崩壊の確率を予測する小さな MLP を、テキスト形式の重みで推論する（#325 段10・段11）],
//   依存: [kadoka_shogi_population（個体数・捕獲分析）, kadoka_shogi_alpha_beta（Evaluator）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::population {

// 特徴の数と出力の数。学習器（tools/population/learning）と一致させる。#325 仮の構成。
inline constexpr int kForecastFeatureCount = 8;
inline constexpr int kForecastOutputCount = 4;
// 学習で予測する先の手数（同じ手番側の手の数）。#325 仮の値。
inline constexpr int kForecastHorizonPlies = 4;

using ForecastFeatures = std::array<double, kForecastFeatureCount>;

/* {
  "責務": "ForecastOutput: 予測の出力（k手先の個体数と増加・崩壊の確率）を保持する",
  "フィールド": {
    "own_future": "k手先の自軍の個体数の予測",
    "enemy_future": "k手先の相手の個体数の予測",
    "gain_probability": "k手先に自軍の個体数が現在より増える確率（0〜1）",
    "collapse_probability": "k手先に自軍の個体数が3以上減る確率（0〜1）"
  }
} */
struct ForecastOutput {
    double own_future{0.0};
    double enemy_future{0.0};
    double gain_probability{0.0};
    double collapse_probability{0.0};
};

/* {
  "責務": "forecast_features: 手番側の視点で、局面の特徴を固定順の8個の値にする",
  "処理": ["1: 盤上・持ち駒の個体数（自軍・相手）を数える", "2: 捕獲の候補数、玉の王手、駒価値の差（千点単位）、手数（百手単位）を並べる"],
  "引数": {"position": "特徴を作る局面（変更しない）"},
  "戻り値": "固定順の特徴",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] ForecastFeatures forecast_features(const shogi::Position& position);

/* {
  "責務": "forecast_features_text: 特徴を学習データ用の JSON 配列の文字列にする（有効数字17桁で、小さい差を丸めない）",
  "処理": ["1: 各値を有効数字17桁で書く（倍精度の値を往復できる桁数）", "2: [値, 値, ...] の形に並べる"],
  "引数": {"features": "forecast_features の値"},
  "戻り値": "JSON 配列の文字列（例: [1, 0.5, ...]）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string forecast_features_text(const ForecastFeatures& features);

/* {
  "責務": "ForecastModel: 1隠れ層の MLP（ReLU）の重みを保持し、予測を返す",
  "フィールド": {
    "hidden_": "隠れ層の幅",
    "w1_": "入力から隠れ層への重み（隠れ層×入力、行優先）",
    "b1_": "隠れ層のバイアス",
    "w2_": "隠れ層から出力への重み（出力×隠れ層、行優先）",
    "b2_": "出力のバイアス",
    "residual_": "true なら出力の個体数は現在値（特徴 0・1、2・3）からの増減（sakeyoi_forecast_v2）",
    "digest_": "重みテキストの FNV-1a 64 bit の 16 進表記（設定の identity に使う）"
  },
  "補足": "テキスト形式は 1 行目に 'sakeyoi_forecast_v1 <特徴数> <隠れ層>'（絶対値）か 'sakeyoi_forecast_v2 <特徴数> <隠れ層>'（増減）、続けて w1・b1・w2・b2 を空白区切りで並べる"
} */
class ForecastModel {
  public:
    /* {
      "責務": "ForecastModel::from_text: テキスト形式の重みを読み、形と有限性を検証する",
      "処理": ["1: ヘッダの名前と次元を確かめる", "2: 数値の個数を確かめる", "3: 全ての値が有限かを確かめる"],
      "引数": {"text": "重みのテキスト"},
      "戻り値": "検証済みのモデル",
      "副作用": "なし",
      "エラー": "形式・個数・有限性が違えば std::invalid_argument"
    } */
    [[nodiscard]] static ForecastModel from_text(std::string_view text);

    /* {
      "責務": "ForecastModel::load: ファイルから重みを読む",
      "処理": ["1: ファイルを読む", "2: from_text で検証する"],
      "引数": {"path": "重みファイル"},
      "戻り値": "検証済みのモデル",
      "副作用": "ファイルを読む",
      "エラー": "読めなければ std::runtime_error、形式違いは std::invalid_argument"
    } */
    [[nodiscard]] static ForecastModel load(const std::filesystem::path& path);

    /* {
      "責務": "predict: 特徴から予測を求める",
      "処理": ["1: 隠れ層を ReLU で計算する", "2: 出力を線形に計算する", "3: 確率は logistic で 0〜1 にする"],
      "引数": {"features": "forecast_features の値"},
      "戻り値": "予測",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] ForecastOutput predict(const ForecastFeatures& features) const;

    /* {
      "責務": "digest: 重みの identity を返す",
      "処理": ["1: 生成時に計算した digest を返す"],
      "引数": {},
      "戻り値": "16 進の digest",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] const std::string& digest() const noexcept {
        return digest_;
    }

  private:
    int hidden_{0};
    std::vector<double> w1_{};
    std::vector<double> b1_{};
    std::vector<double> w2_{};
    std::vector<double> b2_{};
    bool residual_{false};
    std::string digest_{};
};

/* {
  "責務": "LearnedPopulationEvaluator: 予測の自軍・相手の個体数と確率から、手番側の視点の評価値を作る学習型評価関数",
  "処理": ["1: 特徴と予測を求める", "2: 現在の個体数の差を per_piece 倍する（正確な値）", "3: 予測の増減と確率の項を作り、±kMaxLearnedTerm（50点）に挟んで加える", "4: ±kPopulationScoreLimit で挟む"],
  "フィールド": {"model_": "予測モデル（生成時に検証済み）"},
  "補足": "係数 100・50 は #325 仮の値。評価値は整数に丸める"
} */
class LearnedPopulationEvaluator final : public alpha_beta::Evaluator {
  public:
    /* {
      "責務": "LearnedPopulationEvaluator: 予測モデルを受け取って評価関数を作る",
      "引数": {"model": "検証済みの予測モデル"},
      "戻り値": "作った評価関数",
      "副作用": "なし",
      "エラー": "なし"
    } */
    explicit LearnedPopulationEvaluator(ForecastModel model);

    /* {
      "責務": "evaluate: 局面の予測から、手番側の視点の評価値を返す",
      "処理": ["1: 特徴を求める", "2: 予測を求める", "3: 係数で合成して整数にする"],
      "引数": {"position": "評価する局面（変更しない）"},
      "戻り値": "手番側の視点のスコア",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

    /* {
      "責務": "model: 使っている予測モデルを返す",
      "処理": ["1: 保持しているモデルを返す"],
      "引数": {},
      "戻り値": "予測モデル",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] const ForecastModel& model() const noexcept {
        return model_;
    }

  private:
    ForecastModel model_;
};

} // namespace kadoka::population
