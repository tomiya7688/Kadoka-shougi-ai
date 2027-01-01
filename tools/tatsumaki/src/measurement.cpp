#include "kadoka/tatsumaki/measurement.hpp"

#include <algorithm>
#include <cmath>

namespace kadoka::shogi::tatsumaki {

// {
//   責務: [sign_test_p_value: 決着した対局の勝ち数と負け数から、片側の符号検定の p 値を求める],
//   処理: [1: n = wins + losses を求め、0 なら 1.0 を返す 2: k = wins..n の 2 項確率（1/2）を対数の階乗で足す 3: 1.0 を上限に丸める],
//   引数: [wins: 勝ち数] [losses: 負け数],
//   戻り値: [p_value: 片側 p 値（0 以上 1 以下）]
// }
double sign_test_p_value(std::uint64_t wins, std::uint64_t losses) {
    const std::uint64_t n = wins + losses;
    if (n == 0) {
        return 1.0;
    }
    const double log_half_pow = static_cast<double>(n) * std::log(0.5);
    double tail = 0.0;
    // 浮動小数の誤差を抑えるため、確率を対数で足してから指数に戻す（n が大きくても桁あふれしない）
    for (std::uint64_t k = wins; k <= n; ++k) {
        const double log_choose = std::lgamma(static_cast<double>(n) + 1.0) -
                                  std::lgamma(static_cast<double>(k) + 1.0) -
                                  std::lgamma(static_cast<double>(n - k) + 1.0);
        tail += std::exp(log_choose + log_half_pow);
    }
    return std::min(1.0, tail);
}

} // namespace kadoka::shogi::tatsumaki
