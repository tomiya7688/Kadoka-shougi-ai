#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::deep_cfr {

/*
{
  "責務": { "RegretMatchingNode": "1つの情報集合について、行動ごとの累積後悔と平均戦略の分子を保持し、後悔マッチングで現在の戦略を求める" },
  "フィールド": {
    "cumulative_regret": "行動ごとの累積後悔。負の値も保持する",
    "strategy_sum": "行動ごとの戦略の重み付き和。平均戦略の分子になる"
  },
  "補足": [
    "NN による後悔近似（Deep CFR の学習本体）は未実装（依存: 学習基盤、#230）",
    "本クラスは表形式の純粋部分だけを扱う"
  ]
}
*/
class RegretMatchingNode {
  public:
    /*
    {
      "責務": { "RegretMatchingNode": "行動数を指定して、累積後悔と戦略和を0で初期化する" },
      "引数": { "action_count": "行動の個数。1以上でなければならない" },
      "エラー": { "std::invalid_argument": "action_count が 0 の場合" }
    }
    */
    explicit RegretMatchingNode(std::size_t action_count);

    /*
    {
      "責務": { "action_count": "行動の個数を返す" },
      "戻り値": { "action_count": "行動の個数" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::size_t action_count() const;

    /*
    {
      "責務": { "current_strategy": "累積後悔の正の部分を比例配分して現在の戦略を求める（後悔マッチング）" },
      "戻り値": { "current_strategy": "行動ごとの確率。総和は1。全ての後悔が0以下なら一様分布" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::vector<double> current_strategy() const;

    /*
    {
      "責務": { "average_strategy": "戦略和を正規化して平均戦略を求める（ナッシュ均衡への収束先）" },
      "戻り値": { "average_strategy": "行動ごとの平均確率。総和は1。戦略和が0なら一様分布" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::vector<double> average_strategy() const;

    /*
    {
      "責務": { "accumulate": "現在の戦略で行動価値を評価した結果から、後悔と戦略和を更新する" },
      "処理": [
        "現在の戦略 σ を current_strategy で求める",
        "ノード価値 v = Σ σ(a)·value(a) を求める",
        "後悔 regret(a) += reach·(value(a) - v) を加算する",
        "戦略和 strategy_sum(a) += reach·σ(a) を加算する"
      ],
      "引数": {
        "action_values": "行動ごとの価値。action_count と同じ長さでなければならない",
        "reach": "到達確率の重み。0以上の値"
      },
      "戻り値": { "node_value": "現在の戦略によるノード価値 v" },
      "副作用": { "状態": "累積後悔と戦略和を更新する" },
      "エラー": { "std::invalid_argument": "action_values の長さが不一致、または reach が負の場合" }
    }
    */
    double accumulate(std::span<const double> action_values, double reach = 1.0);

    /*
    {
      "責務": { "cumulative_regret": "累積後悔の写しを返す" },
      "戻り値": { "cumulative_regret": "行動ごとの累積後悔" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::vector<double> cumulative_regret() const;

  private:
    std::vector<double> cumulative_regret_;
    std::vector<double> strategy_sum_;
};

/*
{
  "責務": { "regret_matching_strategy": "後悔の列から後悔マッチングの戦略を求める純粋関数" },
  "引数": { "regrets": "行動ごとの後悔。負の値を含んでよい" },
  "戻り値": { "strategy": "正の後悔の比例配分。全て0以下なら一様分布" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "regrets が空の場合" }
}
*/
std::vector<double> regret_matching_strategy(std::span<const double> regrets);

/*
{
  "責務": { "MatrixGameSolution": "2人零和行列ゲームを後悔マッチングで解いた結果を保持する" },
  "フィールド": {
    "row_average_strategy": "行プレイヤーの平均戦略（最大化側）",
    "column_average_strategy": "列プレイヤーの平均戦略（最小化側）",
    "game_value": "平均戦略同士の期待利得 x̄ᵀ A ȳ",
    "exploitability": "平均戦略の悪用可能性 ((A ȳ の最大) - (x̄ᵀ A の最小)) / 2。0 に近いほど均衡に近い"
  },
  "補足": [
    "行プレイヤーは payoff を最大化、列プレイヤーは payoff を最小化する",
    "悪用可能性は非負。均衡では 0"
  ]
}
*/
struct MatrixGameSolution {
    std::vector<double> row_average_strategy;
    std::vector<double> column_average_strategy;
    double game_value{0.0};
    double exploitability{0.0};
};

/*
{
  "責務": { "solve_zero_sum_matrix_game": "2人零和行列ゲームに対し、両者が後悔マッチングで自己対戦して平均戦略を求める" },
  "処理": [
    "両プレイヤーの RegretMatchingNode を行数・列数分だけ用意する",
    "各反復で現在の戦略から行・列の行動価値を求め、両者の後悔を更新する",
    "反復終了後に平均戦略、ゲーム値、悪用可能性を計算する"
  ],
  "引数": {
    "payoff": "行プレイヤーの利得行列 A。A[i][j] は行 i・列 j のときの行プレイヤーの利得。非空かつ各行の長さが同じであること",
    "iterations": "自己対戦の反復回数。1以上"
  },
  "戻り値": { "solution": "平均戦略・ゲーム値・悪用可能性" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "payoff が空・非矩形、または iterations が 0 の場合" },
  "補足": [
    "反復回数の既定値は呼び出し側で決める。試験では 20000 を用いる",
    "平均戦略の悪用可能性は O(1/√T) で減少する"
  ]
}
*/
MatrixGameSolution solve_zero_sum_matrix_game(const std::vector<std::vector<double>>& payoff, std::size_t iterations);

} // namespace kadoka::deep_cfr
