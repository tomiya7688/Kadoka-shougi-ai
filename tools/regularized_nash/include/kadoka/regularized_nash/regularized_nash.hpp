#pragma once

/* {
  "責務": "探索なしで非搾取的な方策（Policy）を求めるための正則化ナッシュ均衡の不動点反復と、搾取されにくさ（exploitability）の計算を提供する。DeepNash（R-NaD）の思想を2人零和の行列ゲームに落としたテンプレート（Issue #225）",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::regularized_nash {

/* {
  "責務": {
    "Policy": "1人のプレイヤーの行動の確率分布を表す。各要素は手の確率"
  }
} */
using Policy = std::vector<double>;

/* {
  "責務": {
    "PayoffMatrix": "2人零和ゲームの行プレイヤーの利得行列を保持する。行プレイヤーは利得を最大化し、列プレイヤーは最小化する"
  },
  "処理": [
    "make_payoff_matrix で作られた行列だけを使う（要素数と有限性は作成時に検査済み）"
  ],
  "フィールド": {
    "rows": "行プレイヤーの手の数（1以上）",
    "cols": "列プレイヤーの手の数（1以上）",
    "values": "行優先（row-major）の利得。要素数は rows * cols"
  }
} */
struct PayoffMatrix {
    std::size_t rows = 0;
    std::size_t cols = 0;
    std::vector<double> values;

    /* {
      "責務": "指定した行と列の利得を返す",
      "引数": {
        "row": "行プレイヤーの手の番号（0始まり）",
        "col": "列プレイヤーの手の番号（0始まり）"
      },
      "戻り値": "利得",
      "副作用": "なし",
      "エラー": "行または列が範囲外なら std::out_of_range を投げる"
    } */
    double at(std::size_t row, std::size_t col) const;
};

/* {
  "責務": "利得行列を検査して作る",
  "引数": {
    "rows": "行数（1以上）",
    "cols": "列数（1以上）",
    "values": "行優先の利得。要素数は rows * cols で、全要素は有限でなければならない"
  },
  "戻り値": "検査済みの利得行列",
  "副作用": "なし",
  "エラー": "行数・列数が0、要素数の不一致、有限でない値があれば std::invalid_argument を投げる"
} */
PayoffMatrix make_payoff_matrix(std::size_t rows, std::size_t cols, std::vector<double> values);

/* {
  "責務": "一様分布の方策を作る",
  "引数": {
    "size": "手の数（1以上）"
  },
  "戻り値": "各要素が 1 / size の方策",
  "副作用": "なし",
  "エラー": "size が0なら std::invalid_argument を投げる"
} */
Policy uniform_policy(std::size_t size);

/* {
  "責務": "行プレイヤーの各手について、列プレイヤーの方策に対する期待利得を求める",
  "引数": {
    "matrix": "利得行列",
    "col": "列プレイヤーの方策（要素数は cols）"
  },
  "戻り値": "行ごとの期待利得 (A y)_i",
  "副作用": "なし",
  "エラー": "方策の要素数が一致しない、または確率分布でなければ std::invalid_argument を投げる"
} */
std::vector<double> row_payoffs(const PayoffMatrix& matrix, const Policy& col);

/* {
  "責務": "列プレイヤーの各手について、行プレイヤーの方策に対する期待利得を求める。値が小さいほど列プレイヤーに有利",
  "引数": {
    "matrix": "利得行列",
    "row": "行プレイヤーの方策（要素数は rows）"
  },
  "戻り値": "列ごとの期待利得 (x^T A)_j",
  "副作用": "なし",
  "エラー": "方策の要素数が一致しない、または確率分布でなければ std::invalid_argument を投げる"
} */
std::vector<double> col_payoffs(const PayoffMatrix& matrix, const Policy& row);

/* {
  "責務": "2つの方策の組での行プレイヤーの期待利得 x^T A y を求める",
  "引数": {
    "matrix": "利得行列",
    "row": "行プレイヤーの方策",
    "col": "列プレイヤーの方策"
  },
  "戻り値": "期待利得",
  "副作用": "なし",
  "エラー": "方策が確率分布でなければ std::invalid_argument を投げる"
} */
double expected_payoff(const PayoffMatrix& matrix, const Policy& row, const Policy& col);

/* {
  "責務": "1つの方策（行プレイヤー）の対戦相性を、相手ごとの期待利得として求める。league へ記録する対戦相性の列の元になる純粋関数",
  "引数": {
    "matrix": "利得行列",
    "row": "記録対象の行プレイヤーの方策",
    "opponents": "相手の列プレイヤーの方策の一覧（空でもよい）"
  },
  "戻り値": "相手ごとの期待利得 x^T A y_k。opponents と同じ順序・同じ要素数",
  "副作用": "なし",
  "エラー": "方策が確率分布でない、または要素数が一致しなければ std::invalid_argument を投げる",
  "補足": [
    "league への記録項目（列名、保存先）は未決定（仕様不足）のため、この関数は記録せず値だけを返す",
    "搾取量は exploitability を使う。二つの値を組にした記録形式は league 側の設計で決める"
  ]
} */
std::vector<double> matchup_payoffs(const PayoffMatrix& matrix, const Policy& row,
                                    const std::vector<Policy>& opponents);

/* {
  "責務": "方策の組の搾取量（exploitability, NashConv）を求める。各プレイヤーが相手の方策に対する最善応答へ変えた時の利得の増分の和で、ナッシュ均衡の組では0、搾取されやすい組ほど大きい",
  "引数": {
    "matrix": "利得行列",
    "row": "行プレイヤーの方策",
    "col": "列プレイヤーの方策"
  },
  "戻り値": "搾取量（0以上）。行の増分 max_i (Ay)_i - x^T A y と、列の増分 x^T A y - min_j (x^T A)_j の和",
  "副作用": "なし",
  "エラー": "方策が確率分布でなければ std::invalid_argument を投げる"
} */
double exploitability(const PayoffMatrix& matrix, const Policy& row, const Policy& col);

/* {
  "責務": {
    "ExploitabilityRecord": "1つの方策の搾取量と、相手ごとの対戦相性を、league へ記録できる1行分の値として保持する。保存先・列名は持たず、league 側の設計が決まるまでの値の入れ物とする（Issue #225）"
  },
  "フィールド": {
    "policy_name": "記録対象の方策の名前（空でない）",
    "exploitability": "搾取量（0以上）",
    "opponent_names": "相手の名前の一覧（各要素は空でなく、互いに重複しない）",
    "matchup": "opponent_names と同じ順序・同じ要素数の、相手ごとの期待利得 x^T A y_k"
  },
  "補足": [
    "既定の記録形式は仮に決めた値。league の列名と保存先が決まったら、この構造体をそのまま写す（#225 仕様不足のため未確定）"
  ]
} */
struct ExploitabilityRecord {
    std::string policy_name;
    double exploitability = 0.0;
    std::vector<std::string> opponent_names;
    std::vector<double> matchup;
};

/* {
  "責務": "1つの方策について、搾取量と相手ごとの対戦相性を1行分の記録にまとめる。記録は純粋な値だけを作り、保存はしない",
  "引数": {
    "policy_name": "記録対象の方策の名前（空でない）",
    "matrix": "利得行列",
    "row": "記録対象の行プレイヤーの方策",
    "col": "搾取量を求める時の列プレイヤーの方策",
    "opponent_names": "相手の名前の一覧（各要素は空でなく、互いに重複しない）",
    "opponents": "相手の列プレイヤーの方策の一覧。opponent_names と同じ要素数"
  },
  "戻り値": "搾取量と相手ごとの対戦相性を持つ記録",
  "副作用": "なし",
  "エラー": "名前が空・重複、名前と方策の数の不一致、または方策が不正なら std::invalid_argument を投げる",
  "補足": [
    "搾取量は exploitability(matrix, row, col) と同じ値、対戦相性は matchup_payoffs(matrix, row, opponents) と同じ値"
  ]
} */
ExploitabilityRecord make_exploitability_record(const std::string& policy_name, const PayoffMatrix& matrix,
                                                const Policy& row, const Policy& col,
                                                const std::vector<std::string>& opponent_names,
                                                const std::vector<Policy>& opponents);

/* {
  "責務": {
    "RegularizedNashOptions": "正則化ナッシュ均衡の不動点反復の設定を保持する"
  },
  "フィールド": {
    "regularization": "正則化の強さ τ（0より大きい有限値）。大きいほど参照方策に近い方策になり、0に近いほど元のゲームのナッシュ均衡に近づく",
    "step_size": "1反復で新しい方策へ寄せる重み η（0より大きく1以下）。固定点は η に依らない",
    "max_iterations": "反復の上限（1以上）",
    "tolerance": "方策の最大変化量がこの値以下なら収束とみなす（0以上）"
  },
  "補足": [
    "既定値は、確率の誤差が十分小さくなる範囲で、実装の検証用ゲームで収束する値として定めた"
  ]
} */
struct RegularizedNashOptions {
    double regularization = 1.0;
    double step_size = 0.1;
    std::size_t max_iterations = 10000;
    double tolerance = 1e-10;
};

/* {
  "責務": {
    "RegularizedNashResult": "正則化ナッシュ均衡の反復の結果を保持する"
  },
  "フィールド": {
    "row": "行プレイヤーの方策",
    "col": "列プレイヤーの方策",
    "exploitability": "元のゲームでの搾取量。正則化の分だけ0より大きくなり得る",
    "iterations": "実行した反復の回数",
    "converged": "方策の変化が tolerance 以下で止まったかどうか"
  }
} */
struct RegularizedNashResult {
    Policy row;
    Policy col;
    double exploitability = 0.0;
    std::size_t iterations = 0;
    bool converged = false;
};

/* {
  "責務": "参照方策を正則化の基準として、2人零和ゲームの正則化ナッシュ均衡を不動点反復で求める。各反復は、相手の期待利得に対して参照方策からのずれを罰した対数線形の更新を、重み η で既存の方策へ寄せる。不動点では x ∝ 参照 * exp((Ay)/τ)、y ∝ 参照 * exp(-(x^T A)/τ) が成り立つ",
  "引数": {
    "matrix": "利得行列",
    "row_reference": "行プレイヤーの参照方策（全要素が正で、要素数は rows）",
    "col_reference": "列プレイヤーの参照方策（全要素が正で、要素数は cols）",
    "options": "反復の設定"
  },
  "戻り値": "方策、搾取量、反復回数、収束の有無",
  "副作用": "なし",
  "エラー": "参照方策の要素が0以下・有限でない、要素数が一致しない、設定値が範囲外なら std::invalid_argument を投げる",
  "補足": [
    "初期方策は参照方策とする。全要素が正のままなので、対数の計算は安全",
    "収束しなくても最後の方策を返す。converged で判定する"
  ]
} */
RegularizedNashResult solve_regularized_nash(const PayoffMatrix& matrix, const Policy& row_reference,
                                             const Policy& col_reference, const RegularizedNashOptions& options = {});

} /* namespace kadoka::regularized_nash */
