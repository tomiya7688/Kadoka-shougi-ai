#include "kadoka/distribution_shift/tv_ball.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <string>

namespace kadoka::distribution_shift {
namespace {

/* {
  "責務": "確率の合計が1から許容誤差を超えて外れないことを確かめるための許容誤差を与える",
  "補足": [
    "1e-9 は robust_loss.hpp の確率の許容誤差と同じ（Issue #287）"
  ]
} */
constexpr double kProbabilityTolerance = 1e-9;

/* {
  "責務": "基準分布と損失の件数・有限性・合計1・半径の範囲を検証する",
  "処理": [
    "件数が0・件数の不一致を拒否する",
    "損失が非有限、確率が負・非有限・合計が1から外れるものを拒否する",
    "半径が非有限または0から1の外なら拒否する"
  ],
  "引数": {
    "losses": "区分ごとの損失",
    "base": "基準となる区分ごとの確率",
    "radius": "全変動距離の半径"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検証に失敗したら invalid_argument を送出する"
  ]
} */
void validate_inputs(std::span<const double> losses, std::span<const double> base, double radius) {
    if (losses.empty())
        throw std::invalid_argument("tv ball: outcome count must be positive");
    if (losses.size() != base.size())
        throw std::invalid_argument("tv ball: losses and base probabilities differ in size");
    for (double loss : losses) {
        if (!std::isfinite(loss))
            throw std::invalid_argument("tv ball: loss must be finite");
    }
    double sum = 0.0;
    for (double p : base) {
        if (!std::isfinite(p) || p < 0.0)
            throw std::invalid_argument("tv ball: base probability must be finite and non-negative");
        sum += p;
    }
    if (std::abs(sum - 1.0) > kProbabilityTolerance)
        throw std::invalid_argument("tv ball: base probabilities must sum to 1");
    if (!std::isfinite(radius) || radius < 0.0 || radius > 1.0)
        throw std::invalid_argument("tv ball: radius must be within [0, 1]");
}

} // namespace

/* {
  "責務": "基準分布から全変動距離で半径以内の分布のうち、期待損失が最大のものを求める",
  "処理": [
    "入力を検証する",
    "損失が最大の区分（同点は添字の小さい方）を選ぶ",
    "他の区分の確率の合計と半径の小さい方を移動量とし、その量を最大の区分へ加える",
    "移動量は損失の小さい区分から順に、各区分の確率を超えないように取り除く",
    "移した後の分布で期待損失を求める"
  ],
  "引数": {
    "losses": "区分ごとの損失",
    "base": "基準となる区分ごとの確率",
    "radius": "全変動距離の半径（0以上1以下）"
  },
  "戻り値": {
    "worst": "最悪の期待損失と、その分布"
  },
  "副作用": [],
  "エラー": [
    "入力が不正なら invalid_argument を送出する"
  ]
} */
TvWorstCase worst_case_tv_ball(std::span<const double> losses, std::span<const double> base, double radius) {
    validate_inputs(losses, base, radius);

    const std::size_t count = losses.size();
    std::size_t top = 0;
    for (std::size_t i = 1; i < count; ++i) {
        if (losses[i] > losses[top])
            top = i;
    }

    double capacity = 0.0;
    std::vector<std::size_t> others;
    others.reserve(count - 1);
    for (std::size_t i = 0; i < count; ++i) {
        if (i == top)
            continue;
        capacity += base[i];
        others.push_back(i);
    }
    const double moved = std::min(radius, capacity);

    // 損失の小さい区分から順に取り除く（同点は添字の小さい方を先にする）。
    std::sort(others.begin(), others.end(), [&losses](std::size_t a, std::size_t b) {
        if (losses[a] != losses[b])
            return losses[a] < losses[b];
        return a < b;
    });

    TvWorstCase worst;
    worst.distribution.assign(base.begin(), base.end());
    worst.distribution[top] += moved;
    double remaining = moved;
    for (std::size_t i : others) {
        if (remaining <= 0.0)
            break;
        const double take = std::min(worst.distribution[i], remaining);
        worst.distribution[i] -= take;
        remaining -= take;
    }

    worst.value = 0.0;
    for (std::size_t i = 0; i < count; ++i)
        worst.value += losses[i] * worst.distribution[i];
    return worst;
}

} // namespace kadoka::distribution_shift
