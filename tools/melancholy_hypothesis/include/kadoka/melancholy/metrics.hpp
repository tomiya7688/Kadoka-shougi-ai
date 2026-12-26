#pragma once

/*
{
  "責務": "どこか物憂げな少女（#418）の仮説集合から、科学性の指標のうち盤面に依存せず算出できるものを求める",
  "依存": "hypothesis.hpp のみ。盤面・探索・対局結果には依存しない"
}
*/

#include "kadoka/melancholy/hypothesis.hpp"

#include <cstddef>
#include <optional>

namespace kadoka::melancholy {

/*
{
  "責務": { "SetMetrics": "仮説（#418）集合の現時点の件数と、予測の検査結果から求める指標を保持する" },
  "フィールド": {
    "entries": "反証済み・改訂済みを含む全仮説（#418）の数",
    "live": "容量に数えられる生存仮説（#418）の数",
    "falsified": "Falsified の仮説（#418）の数",
    "revised": "Revised の仮説（#418）の数（改訂元。系譜として残る）",
    "predictions_tested": "検査済みの予測の数",
    "predictions_failed": "検査済みで外れた（反例になった）予測の数",
    "prediction_accuracy": "HypothesisPredictionAccuracy。(検査済み - 外れ) / 検査済み。検査済みが0件なら空",
    "falsification_rate": "FalsificationRate。falsified / entries。仮説（#418）が0件なら空",
    "debt": "HypothesisDebt の件数（生存仮説（#418）のうち未検査の予測を持つもの）"
  },
  "補足": [
    "確率の比は厳密な事後確率と呼ばない。件数だけから求める素朴な比率である",
    "反証率は仮説（#418）の総数に対する比で、反証の質（決定的だったか）は含まない"
  ]
}
*/
struct SetMetrics {
    std::size_t entries = 0;
    std::size_t live = 0;
    std::size_t falsified = 0;
    std::size_t revised = 0;
    std::size_t predictions_tested = 0;
    std::size_t predictions_failed = 0;
    std::optional<double> prediction_accuracy;
    std::optional<double> falsification_rate;
    std::size_t debt = 0;
};

/*
{
  "責務": { "measure_set": "仮説（#418）集合の全仮説を走査して SetMetrics を求める" },
  "処理": [
    "全仮説（#418）の状態を数え、Falsified と Revised の件数を求める",
    "各予測について、検査済みの件数と、検査済みかつ外れた件数を数える",
    "予測の正解率と反証率を、分母が0でない時だけ求める",
    "hypothesis_debt で負債の件数を求める"
  ],
  "引数": { "set": "指標を求める仮説（#418）集合。読み取りだけを行う" },
  "戻り値": { "metrics": "件数と指標を納めた SetMetrics" },
  "副作用": ["なし"]
}
*/
SetMetrics measure_set(const HypothesisSet& set);

} /* namespace kadoka::melancholy */
