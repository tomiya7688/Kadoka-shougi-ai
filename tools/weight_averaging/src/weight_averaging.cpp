#include "kadoka/training/weight_averaging.hpp"

#include <cmath>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::training {
namespace {

/*
{
  "責務": {
    "require_finite_nonempty": "重みベクトルが空でなく、全成分が有限であることを検査する"
  },
  "処理": [
    "空なら invalid_argument を投げる",
    "NaN または無限大の成分があれば invalid_argument を投げる"
  ],
  "引数": {
    "weights": "検査する重みベクトル",
    "name": "エラー文に出す引数名"
  },
  "戻り値": {
    "void": "問題がなければ何もしない"
  },
  "エラー": {
    "invalid_argument": "空、または有限でない成分がある場合"
  }
}
*/
void require_finite_nonempty(std::span<const double> weights, const char* name) {
    if (weights.empty())
        throw std::invalid_argument(std::string(name) + " は空にできません");
    for (double value : weights) {
        if (!std::isfinite(value))
            throw std::invalid_argument(std::string(name) + " に有限でない値があります");
    }
}

/*
{
  "責務": {
    "require_same_size": "2つの重みベクトルのサイズが一致することを検査する"
  },
  "処理": [
    "サイズが異なれば invalid_argument を投げる"
  ],
  "引数": {
    "lhs_size": "左辺のサイズ",
    "rhs_size": "右辺のサイズ"
  },
  "戻り値": {
    "void": "一致すれば何もしない"
  },
  "エラー": {
    "invalid_argument": "サイズが一致しない場合"
  }
}
*/
void require_same_size(std::size_t lhs_size, std::size_t rhs_size) {
    if (lhs_size != rhs_size)
        throw std::invalid_argument("重みベクトルのサイズが一致しません");
}

} // namespace

void ema_update(std::vector<double>& ema, std::span<const double> current, double decay) {
    // 減衰率は 0 以上 1 未満に限る。NaN もこの判定で拒否する。
    if (!(decay >= 0.0 && decay < 1.0))
        throw std::invalid_argument("decay は 0 以上 1 未満である必要があります");
    require_finite_nonempty(current, "current");

    // 空のemaは初回の更新として current で初期化する。
    if (ema.empty()) {
        ema.assign(current.begin(), current.end());
        return;
    }
    require_same_size(ema.size(), current.size());

    // 失敗時に ema を壊さないよう、いったん新しい値を作ってから置き換える。
    std::vector<double> next(ema.size());
    for (std::size_t i = 0; i < ema.size(); ++i)
        next[i] = decay * ema[i] + (1.0 - decay) * current[i];
    ema = std::move(next);
}

void swa_add(SwaAverage& average, std::span<const double> current) {
    require_finite_nonempty(current, "current");

    // 初回は current をそのまま平均の初期値にする。
    if (average.count == 0) {
        average.weights.assign(current.begin(), current.end());
        average.count = 1;
        return;
    }
    require_same_size(average.weights.size(), current.size());

    // 既存の平均に、取り込み後の回数で割った差分を足す。失敗時は変更しないよう、新しい値を作ってから置き換える。
    const double denominator = static_cast<double>(average.count + 1);
    std::vector<double> next(average.weights.size());
    for (std::size_t i = 0; i < next.size(); ++i)
        next[i] = average.weights[i] + (current[i] - average.weights[i]) / denominator;
    average.weights = std::move(next);
    ++average.count;
}

WeightDifference weight_difference(std::span<const double> lhs, std::span<const double> rhs) {
    require_finite_nonempty(lhs, "lhs");
    require_finite_nonempty(rhs, "rhs");
    require_same_size(lhs.size(), rhs.size());

    WeightDifference result;
    double squared_sum = 0.0;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        const double diff = lhs[i] - rhs[i];
        if (!std::isfinite(diff))
            throw std::invalid_argument("重みの差が有限になりません");
        const double abs_diff = std::fabs(diff);
        if (abs_diff > result.max_abs)
            result.max_abs = abs_diff;
        squared_sum += diff * diff;
    }
    result.l2 = std::sqrt(squared_sum);
    if (!std::isfinite(result.l2))
        throw std::invalid_argument("重みの差のノルムが有限になりません");
    return result;
}

} // namespace kadoka::training
