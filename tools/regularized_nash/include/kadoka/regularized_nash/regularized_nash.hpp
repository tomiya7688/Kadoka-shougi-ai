#pragma once

/* {
  "責務": "探索なしの非搾取的Policyの核（Issue #225）を提供する。正則化Nash更新（mirror-descent型の乗法更新）、相手の戦略に対する搾取可能性、自己対戦による方策更新の制御を、標準ライブラリだけで計算する",
  "依存": [
    "標準ライブラリのみ（Core・学習器・Policy保存には依存しない）"
  ],
  "補足": "ゲームは有限の二人零和行列ゲームとし、行プレイヤーが x^T A y を最大化する。評価値は行側（方策側）から見て高いほど良い。Core（局面の合法手・終局）への接続と学習データの生成は別Issueの責務"
} */

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::regularized_nash {

/* {
  "責務": "PayoffMatrix: 行（自分の行動）と列（相手の行動）ごとの利得を保持する有限行列",
  "フィールド": {
    "rows": "自分の行動数（1以上）",
    "cols": "相手の行動数（1以上）",
    "values": "行優先（row-major）の利得。要素数は rows * cols で、すべて有限な実数"
  },
  "補足": "直接の集成体初期化は避け、from_rows で検証付きに作る"
} */
struct PayoffMatrix {
    std::size_t rows = 0;
    std::size_t cols = 0;
    std::vector<double> values{};

    /* {
      "責務": "行の二次元配列から検証付きの利得行列を作る",
      "処理": ["空でない長方形であることを確かめる", "すべての要素が有限であることを確かめる", "行優先に並べ替える"],
      "引数": {"rows": "各行の利得。全行の列数は同じであること"},
      "戻り値": "作った利得行列",
      "エラー": "空、長方形でない、非有限の値を含む場合は std::invalid_argument を投げる"
    } */
    static PayoffMatrix from_rows(const std::vector<std::vector<double>>& rows);

    /* {
      "責務": "指定した行と列の利得を返す",
      "引数": {"row": "行の添字（0始まり、rows未満）", "col": "列の添字（0始まり、cols未満）"},
      "戻り値": "利得 A[row][col]",
      "エラー": "添字が範囲外なら std::invalid_argument を投げる"
    } */
    double at(std::size_t row, std::size_t col) const;
};

/* {
  "責務": "RegularizedNashOptions: 正則化Nash更新の学習率・正則化の強さ・反復の上限・収束判定を保持する",
  "フィールド": {
    "step_size": "更新の学習率（0より大きく、有限）",
    "regularization": "参照方策へ引き寄せる強さ（0以上、有限）。step_size * regularization は1以下であること",
    "max_iterations": "自己対戦更新の反復上限（0以上）",
    "tolerance": "搾取可能性がこの値以下なら収束とみなす（0以上）",
    "game_value": "ゲームの価値（対称な零和ゲームでは0）。搾取可能性の基準に使う"
  }
} */
struct RegularizedNashOptions {
    double step_size = 0.1;
    double regularization = 0.1;
    std::size_t max_iterations = 1000;
    double tolerance = 1e-6;
    double game_value = 0.0;
};

/* {
  "責務": "RegularizedNashResult: 自己対戦更新の結果（最終方策、搾取可能性、反復数、収束の有無、履歴）を保持する",
  "フィールド": {
    "policy": "最終の方策（確率の和が1）",
    "exploitability": "最終方策の搾取可能性（0以上になるのは価値との差がある時。対称ゲームでは非負）",
    "iterations": "実行した更新の回数",
    "converged": "搾取可能性が tolerance 以下になって止まったならtrue",
    "history": "初期方策を含む各反復後の搾取可能性の列（長さは iterations + 1）"
  }
} */
struct RegularizedNashResult {
    std::vector<double> policy{};
    double exploitability = 0.0;
    std::size_t iterations = 0;
    bool converged = false;
    std::vector<double> history{};
};

/* {
  "責務": "方策が確率単体（非負で和が1）上にあるかを検査する",
  "処理": ["各要素が有限かつ0以上であることを確かめる", "和が1に近い（誤差1e-9以内）ことを確かめる"],
  "引数": {"policy": "検査する方策", "name": "エラー文に出す引数名"},
  "戻り値": "なし（不正なら例外を投げる）",
  "エラー": "不正な場合は std::invalid_argument を投げる"
} */
void require_simplex(std::span<const double> policy, const char* name);

/* {
  "責務": "相手方策 y に対する自分の行動ごとの期待利得（行動価値）を計算する",
  "処理": ["y が列数と一致し確率単体にあることを確かめる", "q_i = sum_j A[i][j] * y[j] を計算する"],
  "引数": {"payoff": "利得行列", "opponent": "相手の方策"},
  "戻り値": "行動ごとの期待利得の列（長さは rows）",
  "エラー": "不正な入力は std::invalid_argument"
} */
std::vector<double> action_values(const PayoffMatrix& payoff, std::span<const double> opponent);

/* {
  "責務": "自分の方策 x と相手の方策 y の組に対する期待利得を計算する",
  "処理": ["x と y を検査する", "sum_i sum_j x[i] * A[i][j] * y[j] を計算する"],
  "引数": {"payoff": "利得行列", "policy": "自分の方策", "opponent": "相手の方策"},
  "戻り値": "期待利得 x^T A y",
  "エラー": "不正な入力は std::invalid_argument"
} */
double expected_payoff(const PayoffMatrix& payoff, std::span<const double> policy, std::span<const double> opponent);

/* {
  "責務": "相手方策 y に対して自分が取れる最善（最良応答）の利得を返す",
  "処理": ["action_values で行動価値を求める", "その最大値を返す"],
  "引数": {"payoff": "利得行列", "opponent": "相手の方策"},
  "戻り値": "max_i sum_j A[i][j] * y[j]"
} */
double best_response_value(const PayoffMatrix& payoff, std::span<const double> opponent);

/* {
  "責務": "相手の戦略 y に対する方策 x の搾取されやすさ（最良応答との差）を返す。y を既知の相手と見なした局所的な評価",
  "処理": ["最良応答の利得から x の期待利得を引く", "負になる丸め誤差は0に切り上げる"],
  "引数": {"payoff": "利得行列", "policy": "評価する方策 x", "opponent": "相手の方策 y"},
  "戻り値": "best_response_value(y) - x^T A y（0以上）"
} */
double exploitability_against(const PayoffMatrix& payoff, std::span<const double> policy,
                              std::span<const double> opponent);

/* {
  "責務": "方策 x の搾取可能性（相手が最良応答した時の損失）を返す。全相手方策の中での最悪",
  "処理": ["相手の純粋戦略ごとの利得 sum_i x[i] * A[i][j] を求める", "その最小値（相手の最良応答）を取り、ゲームの価値との差を返す"],
  "引数": {"payoff": "利得行列", "policy": "評価する方策 x", "game_value": "ゲームの価値（対称な零和ゲームは0）"},
  "戻り値": "game_value - min_j sum_i x[i] * A[i][j]。0に近いほど搾取されにくい",
  "補足": "負になる丸め誤差は0に切り上げる"
} */
double exploitability(const PayoffMatrix& payoff, std::span<const double> policy, double game_value = 0.0);

/* {
  "責務": "正則化Nash更新の1ステップを計算する。現在の方策を参照方策へ引き寄せつつ、行動価値の高い行動へ確率を移す",
  "処理": [
    "τ = step_size * regularization を求め、0以上1以下を確かめる",
    "各行動 a について log w[a] = (1-τ) log x[a] + τ log ref[a] + step_size * q[a] を計算する（x[a]=0 の項は (1-τ)>0 の時に確率0になる）",
    "最大値を引いて指数をとり、和で割って正規化する"
  ],
  "引数": {
    "current": "現在の方策 x（確率単体）",
    "reference": "参照方策 ref（すべて正。確率単体）",
    "values": "行動価値 q（有限）",
    "step_size": "学習率（0より大きい）",
    "regularization": "正則化の強さ（0以上）"
  },
  "戻り値": "更新後の方策（確率単体）",
  "補足": "x' ∝ x^(1-τ) ref^τ exp(step_size * q) と同値。τ = 0 なら通常の乗法更新（mirror descent）、τ = 1 なら参照方策に行動価値の指数を掛けたもの（行動価値が0なら参照方策そのもの）",
  "エラー": "不正な入力は std::invalid_argument"
} */
std::vector<double> regularized_nash_update(std::span<const double> current, std::span<const double> reference,
                                            std::span<const double> values, double step_size, double regularization);

/* {
  "責務": "自己対戦（相手も同じ方策 x）で正則化Nash更新を反復し、搾取可能性が tolerance 以下になるか反復上限まで続ける",
  "処理": [
    "オプションと入力を検査する",
    "初期方策の搾取可能性を履歴に入れる。tolerance 以下なら即収束とする",
    "各反復で q = A x を求め、regularized_nash_update で方策を更新し、搾取可能性を履歴に追加する",
    "収束した時点または反復上限で止める"
  ],
  "引数": {
    "payoff": "利得行列（行と列は同じ行動集合の対称ゲームを想定）",
    "reference": "参照方策 ref（すべて正）",
    "initial": "初期方策",
    "options": "学習率・正則化・反復上限・収束判定・ゲームの価値"
  },
  "戻り値": "RegularizedNashResult",
  "補足": "相手を別の方策に固定して学習する場合は regularized_nash_update を呼び出し側で繰り返す",
  "エラー": "不正な入力・オプションは std::invalid_argument"
} */
RegularizedNashResult run_self_play(const PayoffMatrix& payoff, std::span<const double> reference,
                                    std::span<const double> initial, const RegularizedNashOptions& options);

} // namespace kadoka::regularized_nash
