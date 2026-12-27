#include "kadoka/lyrical_slime/exploration_metrics.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::lyrical_slime {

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
  "副作用": "なし"
}
*/
double search_capacity(std::uint64_t neural_evals, double wall_clock_seconds) {
    if (!std::isfinite(wall_clock_seconds) || wall_clock_seconds <= 0.0) {
        throw std::invalid_argument("wall_clock_seconds must be a finite positive number");
    }
    return static_cast<double>(neural_evals) / wall_clock_seconds;
}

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
  "副作用": "なし"
}
*/
double exploration_gain(double full_rating, double raw_rating) {
    if (!std::isfinite(full_rating) || !std::isfinite(raw_rating)) {
        throw std::invalid_argument("ratings must be finite numbers");
    }
    return full_rating - raw_rating;
}

} // namespace kadoka::lyrical_slime
