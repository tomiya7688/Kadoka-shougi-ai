#pragma once

#include <cstdint>

namespace kadoka::lyrical_slime {

/*
{
  "責務": {
    "EvaluationTier": "評価の段階を表す（Raw は Policy/Value 単体、Integrated は共通の浅い統合、Full は探索を含む本命）"
  },
  "補足": [
    "Raw / Integrated / Full の区別は Issue #400 の定義に従う",
    "Integrated と Full の実装は探索（Issue #217）に依存するため、本層では値の区別だけを提供する"
  ]
}
*/
enum class EvaluationTier : std::uint8_t {
    Raw,
    Integrated,
    Full,
};

/*
{
  "責務": {
    "search_capacity": "同じ wall-clock 時間に行った neural 評価の回数から SearchCapacity（neural_evals_per_second）を計算する"
  },
  "引数": {
    "neural_evals": "計測区間で行った neural 評価の回数",
    "wall_clock_seconds": "計測区間の wall-clock 時間（秒）"
  },
  "戻り値": "1秒あたりの neural 評価回数",
  "エラー": "wall_clock_seconds が 0 以下、または有限でない時は std::invalid_argument を投げる",
  "副作用": "なし",
  "補足": [
    "式は Issue #400 の SearchCapacity = neural_evals_per_second に従う",
    "実際の評価回数は探索の計測（Issue #217 の後の段）で得るため、本関数は式だけを提供する"
  ]
}
*/
double search_capacity(std::uint64_t neural_evals, double wall_clock_seconds);

/*
{
  "責務": {
    "exploration_gain": "Full の評価から Raw の評価を引き、探索で増えた強さ ExplorationGain を計算する"
  },
  "引数": {
    "full_rating": "Full の評価値（レーティング）",
    "raw_rating": "Raw の評価値（レーティング）"
  },
  "戻り値": "ExplorationGain = FullRating - RawRating",
  "エラー": "どちらかの値が有限でない時は std::invalid_argument を投げる",
  "副作用": "なし",
  "補足": [
    "式は Issue #400 の ExplorationGain = FullRating - RawRating に従う",
    "Raw の評価を犠牲にしてもよい設計のため、正の値で探索の効果を示す（閾値は実測後に定める）"
  ]
}
*/
double exploration_gain(double full_rating, double raw_rating);

} // namespace kadoka::lyrical_slime
