#include "kadoka/learned_compute/win_rate_judge.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::learned_compute {

namespace {

/*
{
  "責務": {
    "wilson_bounds": "得点率pと対局数nからWilsonの区間の下限と上限を求める"
  },
  "処理": [
    "1: z^2 を求める",
    "2: 中心 c = (p + z^2 / (2n)) / (1 + z^2 / n) を求める",
    "3: 半幅 h = z * sqrt(p(1-p)/n + z^2/(4n^2)) / (1 + z^2 / n) を求める",
    "4: 下限と上限を 0 から 1 の範囲に収めて返す"
  ],
  "引数": {
    "p": "得点率（0から1）",
    "n": "対局数（1以上）"
  },
  "戻り値": {
    "bounds": "下限と上限の組"
  },
  "副作用": "なし"
}
*/
std::pair<double, double> wilson_bounds(double p, double n) {
    const double z2 = kWilsonZ95 * kWilsonZ95;
    const double denominator = 1.0 + z2 / n;
    const double center = (p + z2 / (2.0 * n)) / denominator;
    const double variance_term = p * (1.0 - p) / n + z2 / (4.0 * n * n);
    const double half_width = kWilsonZ95 * std::sqrt(variance_term) / denominator;
    const double lower = std::clamp(center - half_width, 0.0, 1.0);
    const double upper = std::clamp(center + half_width, 0.0, 1.0);
    return {lower, upper};
}

} // namespace

/*
{
  "責務": {
    "judge_win_rate": "同一budgetの対局結果から得点率とWilson 95%信頼区間を求め、基準0.5を上回るかを判定する"
  },
  "処理": [
    "1: 合計の対局数が0なら例外を投げる",
    "2: 得点 = 勝ち + 引き分けの半分 として得点率 p を求める",
    "3: Wilsonの区間（z = 1.96）の下限と上限を求め、0から1の範囲に収める",
    "4: 下限が0.5より大きければ higher_than_baseline を true にする"
  ],
  "引数": {
    "counts": "判定する対局結果の勝ち・引き分け・負けの数"
  },
  "戻り値": {
    "judgement": "得点率、信頼区間、基準との判定"
  },
  "エラー": {
    "InvalidArgument": "対局数が0、または対局数が2^53を超えて倍精度で扱えない"
  },
  "副作用": "なし"
}
*/
WinRateJudgement judge_win_rate(const PairedResultCounts& counts) {
    // 2^53 を超えると倍精度で対局数を正確に表せないため拒否する。
    constexpr std::uint64_t kMaxGames = std::uint64_t{1} << 53;
    const std::uint64_t wins = counts.wins;
    const std::uint64_t draws = counts.draws;
    const std::uint64_t losses = counts.losses;
    if (wins > kMaxGames || draws > kMaxGames || losses > kMaxGames || wins + draws > kMaxGames ||
        wins + draws + losses > kMaxGames) {
        throw std::invalid_argument("game counts are too large");
    }
    const std::uint64_t games = wins + draws + losses;
    if (games == 0) {
        throw std::invalid_argument("at least one game is required");
    }

    const double n = static_cast<double>(games);
    // 引き分けは得点0.5として数える。
    const double score = static_cast<double>(wins) + 0.5 * static_cast<double>(draws);
    const double p = score / n;
    const auto [lower, upper] = wilson_bounds(p, n);

    WinRateJudgement judgement;
    judgement.games = games;
    judgement.score_rate = p;
    judgement.wilson_lower_bound = lower;
    judgement.wilson_upper_bound = upper;
    judgement.higher_than_baseline = lower > kBaselineScoreRate;
    return judgement;
}

} // namespace kadoka::learned_compute
