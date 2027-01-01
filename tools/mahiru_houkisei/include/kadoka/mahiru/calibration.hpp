#pragma once

/*
{
  "責務": {
    "mahiru_calibration": "予測勝率と実際の結果、分布の分位点と実際の値を比べ、校正（Brier・log-loss・ECE・分位点カバレッジ）を測る純粋関数を提供する"
  },
  "依存": ["mahiru_distribution（結果分布）"],
  "補足": [
    "勝ちの校正は、勝ちを1、引き分けと負けを0として測る",
    "群別（source・相手・持ち時間別）の測定は、呼び出し側が群ごとに分けて渡す",
    "モデル版と校正版は呼び出し側で分けて記録する（Issue #308）"
  ]
}
*/

#include "kadoka/mahiru/distribution.hpp"

#include <cstddef>
#include <span>

namespace kadoka::mahiru {

/*
{
  "責務": { "ActualResult": "対局の実際の結果を表す" }
}
*/
enum class ActualResult {
    Win,
    Draw,
    Loss,
};

/*
{
  "責務": { "WinSample": "1局面の予測勝率と実際の結果の組を表す" },
  "フィールド": {
    "predicted_win_probability": "予測勝率 [0, 1]",
    "actual": "実際の結果"
  }
}
*/
struct WinSample {
    double predicted_win_probability = 0.0;
    ActualResult actual = ActualResult::Draw;
};

/*
{
  "責務": { "WinCalibrationReport": "予測勝率の校正指標を表す" },
  "フィールド": {
    "count": "対象の局面数",
    "mean_predicted_win": "予測勝率の平均",
    "observed_win_rate": "実際の勝ち率",
    "brier_score": "Brier スコア（小さいほど良い）",
    "log_loss": "log-loss（小さいほど良い）",
    "expected_calibration_error": "ECE（予測勝率のビンごとの |予測 - 実際| の重み付き平均）"
  }
}
*/
struct WinCalibrationReport {
    std::size_t count = 0;
    double mean_predicted_win = 0.0;
    double observed_win_rate = 0.0;
    double brier_score = 0.0;
    double log_loss = 0.0;
    double expected_calibration_error = 0.0;
};

/*
{
  "責務": { "QuantileSample": "1局面の結果分布と実際の値の組を表す" },
  "フィールド": {
    "distribution": "予測した結果分布",
    "actual_value": "実際の結果の値 [-1, 1]"
  }
}
*/
struct QuantileSample {
    OutcomeDistribution distribution;
    double actual_value = 0.0;
};

/*
{
  "責務": { "measure_win_calibration": "予測勝率と実際の結果から校正指標を計算する" },
  "処理": [
    "1: 空でないこと、予測勝率が [0, 1] の有限値であることを確認する",
    "2: Brier・log-loss（確率は極小値で挟んで計算）を平均する",
    "3: 予測勝率を bins 等分し、各ビンの |平均予測 - 勝ち率| を件数で重み付けして ECE を求める"
  ],
  "引数": {
    "samples": "予測勝率と結果の列",
    "bins": "ECE のビン数（1以上）"
  },
  "戻り値": "WinCalibrationReport。不正な入力は std::invalid_argument"
}
*/
WinCalibrationReport measure_win_calibration(std::span<const WinSample> samples, std::size_t bins);

/*
{
  "責務": { "quantile_coverage": "実際の値が予測した q 分位点以下に入る割合を求める" },
  "処理": [
    "1: 空でないこと、q が (0, 1] にあることを確認する",
    "2: 各局面の結果分布を検証し、実際の値が q 分位点以下なら数える",
    "3: 数えた件数を全件数で割る"
  ],
  "引数": {
    "samples": "結果分布と実際の値の列",
    "q": "分位点の確率 (0, 1]"
  },
  "戻り値": "カバレッジ [0, 1]。校正が良ければ q に近い。不正な入力は std::invalid_argument"
}
*/
double quantile_coverage(std::span<const QuantileSample> samples, double q);

} // namespace kadoka::mahiru
