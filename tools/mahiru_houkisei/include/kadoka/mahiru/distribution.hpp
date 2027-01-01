#pragma once

/*
{
  "責務": {
    "mahiru_distribution": "真昼のほうき星の結果分布（勝ち・引き分け・負けを [-1, 1] の離散値で表す分布）と、平均・勝率・分散・下側/上側CVaR・分位点・エントロピーを計算する純粋関数を提供する"
  },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "値は [-1, 1] で、正が勝ち、0が引き分け、負が負け",
    "支持点は2点以上の昇順・重複なしの有限値、確率は非負で合計1（許容差 1e-9）",
    "盤面・探索・分布の推定は含まない。分布は呼び出し側が作る",
    "不正な入力は std::invalid_argument で拒否する（Issue #308）"
  ]
}
*/

#include <cstddef>
#include <vector>

namespace kadoka::mahiru {

/*
{
  "責務": { "OutcomeDistribution": "支持点ごとの確率で表した結果分布を保持する" },
  "補足": ["直接組み立てた値は validate_distribution で検証してから使う"]
}
*/
struct OutcomeDistribution {
    std::vector<double> support;       // 各ビンの代表値（昇順、[-1, 1]）
    std::vector<double> probabilities; // 各ビンの確率（非負、合計1）
};

/*
{
  "責務": { "DistributionLevels": "下振れ・上振れ（逆転）を数える水準を表す" },
  "フィールド": {
    "downside_level": "この値以下を下振れとして数える（既定 -0.5、仮の値 #308）",
    "upside_level": "この値以上を上振れ・逆転として数える（既定 0.5、仮の値 #308）"
  }
}
*/
struct DistributionLevels {
    double downside_level = -0.5; // 仮の値 #308
    double upside_level = 0.5;    // 仮の値 #308
};

/*
{
  "責務": { "DistributionMetrics": "1つの結果分布から計算した指標の束を表す" },
  "フィールド": {
    "expected_value": "平均値（期待値）",
    "win_probability": "値が正の確率（勝率）",
    "variance": "分散",
    "downside_probability": "downside_level 以下の確率",
    "comeback_probability": "upside_level 以上の確率",
    "cvar_lower": "下側 alpha 分位の平均（最悪側の平均）",
    "cvar_upper": "上側 alpha 分位の平均（上振れ側の平均）",
    "entropy": "正規化エントロピー [0, 1]（不確実性）"
  }
}
*/
struct DistributionMetrics {
    double expected_value = 0.0;
    double win_probability = 0.0;
    double variance = 0.0;
    double downside_probability = 0.0;
    double comeback_probability = 0.0;
    double cvar_lower = 0.0;
    double cvar_upper = 0.0;
    double entropy = 0.0;
};

/*
{
  "責務": {
    "make_outcome_distribution": "支持点と確率から検証済みの結果分布を作る"
  },
  "処理": ["1: 2つの配列を OutcomeDistribution に入れる", "2: validate_distribution で検証する"],
  "引数": {
    "support": "各ビンの代表値",
    "probabilities": "各ビンの確率"
  },
  "戻り値": "検証済みの OutcomeDistribution。不正なら std::invalid_argument"
}
*/
OutcomeDistribution make_outcome_distribution(std::vector<double> support, std::vector<double> probabilities);

/*
{
  "責務": {
    "validate_distribution": "結果分布の支持点と確率が仕様を満たすかを検査する"
  },
  "処理": [
    "1: 支持点が2点以上で、確率数と一致することを確認する",
    "2: 支持点が有限・[-1, 1]・昇順・重複なしであることを確認する",
    "3: 確率が有限・非負で、合計が1（許容差 1e-9）であることを確認する"
  ],
  "引数": { "distribution": "検査する結果分布" },
  "戻り値": "なし。不正なら std::invalid_argument"
}
*/
void validate_distribution(const OutcomeDistribution& distribution);

/*
{
  "責務": { "uniform_support": "[-1, 1] を等間隔に分けたビンの中点を作る" },
  "処理": ["1: 各ビン i の中点 -1 + 2 * (i + 0.5) / bins を求める"],
  "引数": { "bins": "ビン数（2以上）" },
  "戻り値": "昇順の支持点。bins が2未満なら std::invalid_argument"
}
*/
std::vector<double> uniform_support(std::size_t bins);

/*
{
  "責務": { "expected_value": "結果分布の平均値を求める" },
  "処理": ["1: 検証する", "2: 支持点と確率の積の総和を返す"],
  "引数": { "distribution": "結果分布" },
  "戻り値": "平均値 [-1, 1]"
}
*/
double expected_value(const OutcomeDistribution& distribution);

/*
{
  "責務": { "win_probability": "値が正になる確率（勝率）を求める" },
  "処理": ["1: 検証する", "2: 支持点が正のビンの確率を合計する"],
  "引数": { "distribution": "結果分布" },
  "戻り値": "勝率 [0, 1]。引き分けビン（0）は勝ちに数えない"
}
*/
double win_probability(const OutcomeDistribution& distribution);

/*
{
  "責務": { "variance": "結果分布の分散を求める" },
  "処理": ["1: 平均を求める", "2: 確率で重みづけした (値 - 平均)^2 の総和を返す"],
  "引数": { "distribution": "結果分布" },
  "戻り値": "分散 0以上"
}
*/
double variance(const OutcomeDistribution& distribution);

/*
{
  "責務": { "probability_at_most": "値が level 以下になる確率を求める" },
  "処理": ["1: 検証と有限性を確認する", "2: 支持点が level 以下のビンの確率を合計する"],
  "引数": {
    "distribution": "結果分布",
    "level": "境界値（有限）"
  },
  "戻り値": "確率 [0, 1]"
}
*/
double probability_at_most(const OutcomeDistribution& distribution, double level);

/*
{
  "責務": { "probability_at_least": "値が level 以上になる確率を求める" },
  "処理": ["1: 検証と有限性を確認する", "2: 支持点が level 以上のビンの確率を合計する"],
  "引数": {
    "distribution": "結果分布",
    "level": "境界値（有限）"
  },
  "戻り値": "確率 [0, 1]"
}
*/
double probability_at_least(const OutcomeDistribution& distribution, double level);

/*
{
  "責務": { "cvar_lower": "最悪側 alpha 確率分の条件付き平均（下側CVaR）を求める" },
  "処理": [
    "1: alpha を検証する",
    "2: 小さい支持点から確率を alpha 分だけ取る（端のビンは按分）",
    "3: 取った値の加重和を alpha で割って返す"
  ],
  "引数": {
    "distribution": "結果分布",
    "alpha": "尾部の確率 (0, 1]"
  },
  "戻り値": "下側CVaR [-1, 1]。alpha = 1 なら平均値と一致する"
}
*/
double cvar_lower(const OutcomeDistribution& distribution, double alpha);

/*
{
  "責務": { "cvar_upper": "上側 alpha 確率分の条件付き平均（上側CVaR）を求める" },
  "処理": [
    "1: alpha を検証する",
    "2: 大きい支持点から確率を alpha 分だけ取る（端のビンは按分）",
    "3: 取った値の加重和を alpha で割って返す"
  ],
  "引数": {
    "distribution": "結果分布",
    "alpha": "尾部の確率 (0, 1]"
  },
  "戻り値": "上側CVaR [-1, 1]。alpha = 1 なら平均値と一致する"
}
*/
double cvar_upper(const OutcomeDistribution& distribution, double alpha);

/*
{
  "責務": { "quantile_value": "累積確率が q に達する最初の支持点を求める" },
  "処理": [
    "1: q を (0, 1] で検証する",
    "2: 小さい支持点から累積確率を足し、q 以上になった支持点を返す",
    "3: 丸め誤差で届かない場合は最大の支持点を返す"
  ],
  "引数": {
    "distribution": "結果分布",
    "q": "分位点の確率 (0, 1]"
  },
  "戻り値": "分位点の値 [-1, 1]"
}
*/
double quantile_value(const OutcomeDistribution& distribution, double q);

/*
{
  "責務": { "normalized_entropy": "結果分布のエントロピーを支持点数の対数で正規化して求める" },
  "処理": ["1: 確率 p > 0 について -p log p の総和を求める", "2: ビン数の自然対数で割る"],
  "引数": { "distribution": "結果分布" },
  "戻り値": "正規化エントロピー [0, 1]。一点に集中すると 0"
}
*/
double normalized_entropy(const OutcomeDistribution& distribution);

/*
{
  "責務": { "measure_distribution": "1つの結果分布から全指標をまとめて計算する" },
  "処理": [
    "1: 分布・水準・alpha を検証する",
    "2: 平均・勝率・分散・下振れ・逆転・CVaR・エントロピーを計算する"
  ],
  "引数": {
    "distribution": "結果分布",
    "levels": "下振れ・上振れの水準",
    "tail_alpha": "CVaR の尾部確率 (0, 1]"
  },
  "戻り値": "DistributionMetrics。不正な入力は std::invalid_argument"
}
*/
DistributionMetrics measure_distribution(const OutcomeDistribution& distribution, const DistributionLevels& levels,
                                         double tail_alpha);

} // namespace kadoka::mahiru
