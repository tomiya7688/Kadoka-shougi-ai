#ifndef KADOKA_PSRO_POOL_MATH_HPP
#define KADOKA_PSRO_POOL_MATH_HPP

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::psro {

// 対戦結果の行列。payoff[i][j] は行側（プールの戦略 i）の列側（相手 j）に対する得点（任意の有限値）。
using Matrix = std::vector<std::vector<double>>;

/*
{
  "責務": {
    "NashApproximation": "ゼロ和行列ゲームの近似混合戦略と、その搾取可能性を保持する"
  },
  "フィールド": {
    "row": "行側（プール）の混合戦略。総和は1",
    "col": "列側（相手）の混合戦略。総和は1",
    "value": "行側の期待得点 p^T A q",
    "exploitability": "NashConv。0に近いほど均衡に近い。0以上",
    "iterations": "実行した反復回数"
  },
  "補足": [
    "平均戦略を返すため、途中の戦略ではなく反復回数に応じて近似の精度が上がる",
    "近似の精度は exploitability で確かめる。0 を保証しない"
  ]
}
*/
struct NashApproximation {
    std::vector<double> row;
    std::vector<double> col;
    double value = 0.0;
    double exploitability = 0.0;
    std::size_t iterations = 0;
};

/*
{
  "責務": {
    "solve_zero_sum": "ゼロ和行列ゲームの近似混合戦略を Regret Matching+ の同時更新で求める"
  },
  "処理": [
    "1: 両者の後悔値を0以上に保ちながら各反復で戦略を更新する",
    "2: 各反復で使った戦略の平均を最終戦略とする",
    "3: 平均戦略の NashConv を計算して返す"
  ],
  "引数": {
    "payoff": "行側の得点行列。空でなく、矩形で、全要素が有限値でなければならない",
    "iterations": "反復回数。1以上でなければならない"
  },
  "戻り値": "近似混合戦略、期待得点、搾取可能性、反復回数",
  "エラー": {
    "invalid_argument": "行列が不正、または反復回数が0のとき"
  }
}
*/
NashApproximation solve_zero_sum(const Matrix& payoff, std::size_t iterations);

/*
{
  "責務": {
    "exploitability": "与えた混合戦略の組の NashConv（両者の最大利得の和）を計算する"
  },
  "処理": [
    "1: 行側の最良応答の得点 max_i (A q)_i と期待得点 p^T A q の差を求める",
    "2: 列側の最良応答の損失 p^T A q と min_j (p^T A)_j の差を求める",
    "3: 両者の差を加算する"
  ],
  "引数": {
    "payoff": "行側の得点行列",
    "row": "行側の混合戦略。長さは行数と一致し、非負で総和1",
    "col": "列側の混合戦略。長さは列数と一致し、非負で総和1"
  },
  "戻り値": "NashConv。均衡では0、0以上の値",
  "エラー": {
    "invalid_argument": "行列または戦略が不正なとき"
  }
}
*/
double exploitability(const Matrix& payoff, std::span<const double> row, std::span<const double> col);

/*
{
  "責務": {
    "best_response_value": "相手の混合戦略に対して、行側が得られる最大の期待得点を計算する"
  },
  "処理": [
    "1: 各行 i について (A q)_i を計算する",
    "2: 最大値を返す"
  ],
  "引数": {
    "payoff": "行側の得点行列",
    "col": "相手（列側）の混合戦略。長さは列数と一致"
  },
  "戻り値": "max_i (A q)_i",
  "エラー": {
    "invalid_argument": "行列または戦略が不正なとき"
  }
}
*/
double best_response_value(const Matrix& payoff, std::span<const double> col);

/*
{
  "責務": {
    "accepts_candidate": "候補戦略が現在の均衡に対して十分な得点改善を持つかを判定する（プール追加の利得条件）"
  },
  "処理": [
    "1: 候補の相手列に対する得点と相手の混合戦略の内積を求める",
    "2: 内積から現在の均衡の期待得点を引いて利得を求める",
    "3: 利得が min_gain より厳密に大きければ true を返す"
  ],
  "引数": {
    "candidate_vs_opponents": "候補の相手ごとの得点。有限値",
    "opponent_mix": "現在の相手の混合戦略（総和1）",
    "current_value": "現在の均衡の期待得点。有限値",
    "min_gain": "必要な最小利得。0以上の有限値"
  },
  "戻り値": "利得が min_gain より大きければ true",
  "エラー": {
    "invalid_argument": "長さの不一致、または値が不正なとき"
  }
}
*/
bool accepts_candidate(std::span<const double> candidate_vs_opponents, std::span<const double> opponent_mix,
                       double current_value, double min_gain);

/*
{
  "責務": {
    "is_duplicate_member": "2つの戦略の得点ベクトルが許容差内で一致するか（戦略的に重複するか）を判定する"
  },
  "処理": [
    "1: 両ベクトルの各要素の差の絶対値の最大を求める",
    "2: 最大値が tolerance 以下なら重複とみなす"
  ],
  "引数": {
    "a": "戦略の得点ベクトル",
    "b": "比較する戦略の得点ベクトル。aと同じ長さ",
    "tolerance": "許容差。0以上の有限値"
  },
  "戻り値": "重複とみなすなら true",
  "エラー": {
    "invalid_argument": "長さの不一致、または許容差が不正なとき"
  }
}
*/
bool is_duplicate_member(std::span<const double> a, std::span<const double> b, double tolerance);

/*
{
  "責務": {
    "can_add_to_pool": "候補をプールへ追加してよいか（利得が十分かつ既存メンバーと重複しないか）を判定する"
  },
  "処理": [
    "1: accepts_candidate で利得条件を判定する",
    "2: 既存メンバーのいずれとも is_duplicate_member で重複しないことを確かめる"
  ],
  "引数": {
    "existing_rows": "既存メンバーの得点ベクトルの一覧。候補と同じ長さ",
    "candidate_vs_opponents": "候補の相手ごとの得点",
    "opponent_mix": "現在の相手の混合戦略",
    "current_value": "現在の均衡の期待得点",
    "min_gain": "必要な最小利得",
    "tolerance": "重複判定の許容差"
  },
  "戻り値": "追加してよければ true",
  "エラー": {
    "invalid_argument": "引数の長さや値が不正なとき"
  }
}
*/
bool can_add_to_pool(const Matrix& existing_rows, std::span<const double> candidate_vs_opponents,
                     std::span<const double> opponent_mix, double current_value, double min_gain, double tolerance);

} // namespace kadoka::psro

#endif // KADOKA_PSRO_POOL_MATH_HPP
