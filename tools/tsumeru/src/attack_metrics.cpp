#include "kadoka/tsumeru/attack_metrics.hpp"

#include <cmath>

namespace kadoka::tsumeru {

/* {
  "責務": { "compute_attack_metrics": "対局結果の列から勝率と Wilson 95% 信頼区間を求める" },
  "処理": [
    "結果を数え、未確定を除いた件数 n を求める",
    "n が 0 なら勝率 0、信頼区間は [0, 1] とする",
    "n が 1 以上なら、勝率 p と z = 1.959963984540054 から Wilson の区間を求める"
  ],
  "引数": { "results": "対局結果の列（攻撃側の視点）" },
  "戻り値": { "metrics": "集計結果" },
  "副作用": "なし",
  "エラー": "なし"
} */
AttackMetrics compute_attack_metrics(const std::vector<GameResult>& results) {
    AttackMetrics metrics;
    for (const GameResult result : results) {
        switch (result) {
        case GameResult::AttackWin:
            ++metrics.wins;
            break;
        case GameResult::AttackLoss:
            ++metrics.losses;
            break;
        case GameResult::Draw:
            ++metrics.draws;
            break;
        case GameResult::Unknown:
            ++metrics.unknowns;
            break;
        }
    }

    const std::size_t decided = metrics.wins + metrics.losses + metrics.draws;
    if (decided == 0) {
        return metrics;
    }

    constexpr double kZ = 1.959963984540054;
    const double n = static_cast<double>(decided);
    const double p = static_cast<double>(metrics.wins) / n;
    const double z2n = kZ * kZ / n;
    const double center = (p + z2n / 2.0) / (1.0 + z2n);
    const double half = kZ * std::sqrt(p * (1.0 - p) / n + kZ * kZ / (4.0 * n * n)) / (1.0 + z2n);

    metrics.win_rate = p;
    metrics.ci_low = center - half;
    metrics.ci_high = center + half;
    return metrics;
}

} // namespace kadoka::tsumeru
