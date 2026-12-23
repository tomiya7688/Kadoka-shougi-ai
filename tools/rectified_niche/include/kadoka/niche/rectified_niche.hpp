#ifndef KADOKA_NICHE_RECTIFIED_NICHE_HPP
#define KADOKA_NICHE_RECTIFIED_NICHE_HPP

#include <cstddef>
#include <optional>
#include <vector>

namespace kadoka::niche {

/*
{
  "責務": {
    "PayoffMatrix": "対称ゼロ和ゲームの利得行列。要素 [i][j] は戦略 i の戦略 j に対する期待利得を表す"
  },
  "補足": [
    "利得は [-1, 1] の範囲で、反対称（[i][j] = -[j][i]）であること。勝率から作る場合は 2 × 勝率 - 1 とする",
    "行と列は同じ population の並びに対応する"
  ]
}
*/
using PayoffMatrix = std::vector<std::vector<double>>;

/*
{
  "責務": {
    "kAntisymmetryTolerance": "利得行列の反対称性と有限性を検査するときの許容誤差"
  },
  "補足": [
    "Issue #240 では数値が未指定のため、既存の rating_store の相対誤差 1e-12 と同じ桁にした"
  ]
}
*/
inline constexpr double kAntisymmetryTolerance = 1e-12; /* Issue #240: rating_store の 1e-12 と同じ桁 */

/*
{
  "責務": {
    "NashResult": "対称ゼロ和ゲームの最適混合戦略と、その利用可能性の指標を保持する"
  },
  "フィールド": {
    "strategy": "各戦略の確率。非負で、合計は 1",
    "exploitability": "戦略に対する最善応答の利得の上振れ。0 に近いほど均衡に近い（負の値は 0 に丸める）"
  }
}
*/
struct NashResult {
    std::vector<double> strategy;
    double exploitability = 0.0;
};

/*
{
  "責務": {
    "CycleReport": "利得行列の非推移性（循環）の検出結果を保持する"
  },
  "フィールド": {
    "cyclic_groups": "2 体以上が互いに勝ち負けを循環でたどれる強連結成分。各成分は昇順の戦略 index",
    "has_non_transitive_cycle": "循環する成分が1つでもあるかどうか"
  },
  "補足": [
    "利得が margin を超える向きだけを「勝つ」辺とする有向グラフの強連結成分で判定する",
    "単独の戦略は循環に含めない"
  ]
}
*/
struct CycleReport {
    std::vector<std::vector<std::size_t>> cyclic_groups;
    bool has_non_transitive_cycle = false;
};

/*
{
  "責務": {
    "NicheChampion": "ニッチ（rectified 分布）に対する最善の候補を保持する"
  },
  "フィールド": {
    "niche_target": "ニッチを作った population 側の戦略 index",
    "candidate": "選ばれた候補の index（候補行列の行）",
    "expected_payoff": "候補のニッチに対する期待利得"
  }
}
*/
struct NicheChampion {
    std::size_t niche_target = 0;
    std::size_t candidate = 0;
    double expected_payoff = 0.0;
};

/*
{
  "責務": {
    "validate_payoff_matrix": "利得行列が正方・有限・[-1, 1]・反対称であることを検査する"
  },
  "処理": [
    "行数と各行の長さが一致するか検査する",
    "各要素が有限で [-1, 1] 内か検査する",
    "反対称性を kAntisymmetryTolerance の許容誤差で検査する"
  ],
  "引数": {
    "payoff": "検査する利得行列"
  },
  "戻り値": {
    "なし": "検査を通れば何も返さない"
  },
  "エラー": {
    "std::invalid_argument": "空・非正方・非有限・範囲外・非反対称のとき"
  }
}
*/
void validate_payoff_matrix(const PayoffMatrix& payoff);

/*
{
  "責務": {
    "solve_symmetric_nash": "対称ゼロ和ゲームの最適混合戦略を単体法（Bland 則）で求める"
  },
  "処理": [
    "利得に 2 を加えた正値行列 B = A + 2J を作る",
    "B y <= 1, y >= 0 の下で sum(y) を最大化する線形計画を単体法で解く",
    "sum(y) で正規化して混合戦略を得る",
    "混合戦略に対する最善応答の利得から exploitability を求める"
  ],
  "引数": {
    "payoff": "反対称の利得行列（validate_payoff_matrix の条件を満たすこと）"
  },
  "戻り値": {
    "NashResult": "混合戦略と exploitability"
  },
  "エラー": {
    "std::invalid_argument": "利得行列が条件を満たさないとき",
    "std::runtime_error": "反復回数の上限に達したとき（Bland 則では通常起きない）"
  },
  "補足": [
    "対称ゼロ和ゲームの値は 0 なので、得られた混合戦略は両者の最適戦略になる",
    "exploitability は max(0, max_i (A s)_i) で、厳密な均衡では 0 になる"
  ]
}
*/
NashResult solve_symmetric_nash(const PayoffMatrix& payoff);

/*
{
  "責務": {
    "detect_cycles": "勝ち負けの有向グラフの強連結成分から非推移的な循環を検出する"
  },
  "処理": [
    "利得が margin を超える向きに辺を張る",
    "Warshall 法で到達可能性の閉包を作る",
    "相互に到達できる戦略を1つの成分にまとめ、2 体以上の成分を循環として報告する"
  ],
  "引数": {
    "payoff": "反対称の利得行列",
    "margin": "勝ちとみなす利得の下限。0 以上"
  },
  "戻り値": {
    "CycleReport": "循環の成分と有無"
  },
  "エラー": {
    "std::invalid_argument": "利得行列が不正、または margin が負・非有限のとき"
  }
}
*/
CycleReport detect_cycles(const PayoffMatrix& payoff, double margin = 0.0);

/*
{
  "責務": {
    "rectified_niche_weights": "対象戦略を負かす population 戦略の Nash 重みを正規化した rectified 分布を作る"
  },
  "処理": [
    "各戦略 j について nash[j] * max(0, payoff[j][target]) を計算する",
    "合計で割って確率分布にする",
    "合計が 0 なら対象を負かす Nash 支持が無いため nullopt を返す"
  ],
  "引数": {
    "nash": "population 上の混合戦略（合計 1）",
    "payoff": "反対称の利得行列",
    "target": "ニッチを作る対象の戦略 index"
  },
  "戻り値": {
    "std::optional<std::vector<double>>": "rectified 分布。ニッチが作れないとき nullopt"
  },
  "エラー": {
    "std::invalid_argument": "nash の大きさが行列と違う、負・非有限の値を含む、target が範囲外のとき"
  },
  "補足": [
    "Balduzzi ら（2019）の Rectified Nash の考え方を、本文の要求に合わせて単純化した定義である"
  ]
}
*/
std::optional<std::vector<double>> rectified_niche_weights(const std::vector<double>& nash, const PayoffMatrix& payoff,
                                                           std::size_t target);

/*
{
  "責務": {
    "select_niche_champion": "ニッチの分布に対して期待利得が最大の候補を選ぶ"
  },
  "処理": [
    "候補ごとに、重み付きの期待利得を sum_j w_j * candidate_payoffs[c][j] で計算する",
    "最大値の候補を選ぶ。同点なら候補 index が小さい方を選ぶ"
  ],
  "引数": {
    "niche_target": "ニッチを作った戦略 index（結果に写すだけで計算には使わない）",
    "weights": "rectified 分布（合計 1、非負）",
    "candidate_payoffs": "候補 x population の利得。各行は population の長さと同じ"
  },
  "戻り値": {
    "NicheChampion": "選ばれた候補と期待利得"
  },
  "エラー": {
    "std::invalid_argument": "候補が空、行の長さが不一致、重みの合計が 1 でない、または値が不正なとき"
  }
}
*/
NicheChampion select_niche_champion(std::size_t niche_target, const std::vector<double>& weights,
                                    const PayoffMatrix& candidate_payoffs);

/*
{
  "責務": {
    "add_to_hall_of_fame": "ニッチの champion を殿堂（Hall of Fame）へ重複なく追加する"
  },
  "処理": [
    "既存の殿堂の順序を保つ",
    "champions を順に見て、殿堂に無い index だけを末尾へ追加する"
  ],
  "引数": {
    "hall": "既存の殿堂の戦略 index",
    "champions": "追加候補の戦略 index"
  },
  "戻り値": {
    "std::vector<std::size_t>": "追加後の殿堂。重複は含まない"
  }
}
*/
std::vector<std::size_t> add_to_hall_of_fame(std::vector<std::size_t> hall, const std::vector<std::size_t>& champions);

} // namespace kadoka::niche

#endif
