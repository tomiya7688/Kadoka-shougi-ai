#pragma once

#include <cstddef>
#include <cstdint>

namespace kadoka::learned_compute {

/*
{
  "責務": {
    "PairedResultCounts": "同一のwall-clock budgetで行った対局の勝ち・引き分け・負けの数を保持する（学習方策側から見た値）"
  },
  "フィールド": {
    "wins": "学習方策の勝ち数",
    "draws": "引き分け数（得点は0.5として数える）",
    "losses": "学習方策の負け数"
  },
  "補足": [
    "合計が0の場合は判定できないため、判定関数が拒否する",
    "対局の組み方と集計は呼び出し側の責務とする"
  ]
}
*/
struct PairedResultCounts {
    std::uint64_t wins = 0;
    std::uint64_t draws = 0;
    std::uint64_t losses = 0;
};

/* 基準とする勝率。固定配分の方策に対して五分（得点0.5）であることを表す。 */
inline constexpr double kBaselineScoreRate = 0.5;
/* Wilsonの95%信頼区間に使う標準正規分布の分位点（両側95%に対応する1.96）。 */
inline constexpr double kWilsonZ95 = 1.96;

/*
{
  "責務": {
    "WinRateJudgement": "対局結果から得点率と、その95%信頼区間の下限・上限、基準を上回るかの判定を保持する"
  },
  "フィールド": {
    "games": "集計した対局数（勝ち・引き分け・負けの合計）",
    "score_rate": "得点率（勝ち+引き分けの半分）を対局数で割った値（0から1）",
    "wilson_lower_bound": "得点率のWilson 95%信頼区間の下限",
    "wilson_upper_bound": "得点率のWilson 95%信頼区間の上限",
    "higher_than_baseline": "信頼区間の下限が基準0.5を上回るときtrue"
  },
  "補足": [
    "基準を上回るとは、95%信頼区間の下限が0.5より大きいことを指す",
    "閾値と信頼度は決めた値であり、対局評価の結果で調整していない"
  ]
}
*/
struct WinRateJudgement {
    std::uint64_t games = 0;
    double score_rate = 0.0;
    double wilson_lower_bound = 0.0;
    double wilson_upper_bound = 0.0;
    bool higher_than_baseline = false;
};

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
    "InvalidArgument": "対局数が0、または対局数が大きすぎて計算できない"
  },
  "副作用": "なし"
}
*/
[[nodiscard]] WinRateJudgement judge_win_rate(const PairedResultCounts& counts);

} // namespace kadoka::learned_compute
