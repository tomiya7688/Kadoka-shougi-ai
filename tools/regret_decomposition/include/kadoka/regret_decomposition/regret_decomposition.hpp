#pragma once

/* {
  "責務": "悪手の損失（後悔）を、複数の要因（読み抜け・危険の見落とし・評価の誤りなど）の寄与に分解する純粋部分を提供する（Issue #280）",
  "依存": [
    "kadoka_shogi_minimax_regret（realized_regret による損失の算出）",
    "標準ライブラリのみ"
  ],
  "未実装": "要因の判定の学習・局面の解析・Core への接続は未実装（依存: 学習基盤 / Core）"
} */

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kadoka::regret_decomposition {

/* {
  "責務": {
    "FactorContribution": "悪手の損失のうち、1つの要因が担う寄与の大きさを、要因名と組にして表す"
  },
  "処理": [
    "要因名と寄与の値を保持する"
  ],
  "フィールド": {
    "factor": "要因の名前（空でない。同じ分解の中で一意）",
    "value": "寄与の大きさ（0以上の有限値）"
  },
  "補足": {
    "要因の例": "読み抜け・危険の見落とし・評価の誤り（Issue #280）。名前は呼び出し側が決める"
  }
} */
struct FactorContribution {
    std::string factor;
    double value = 0.0;
};

/* {
  "責務": {
    "FactorShare": "損失全体に占める1つの要因の割合を表す"
  },
  "処理": [
    "要因名と割合を保持する"
  ],
  "フィールド": {
    "factor": "要因の名前（入力と同じ）",
    "share": "割合（0以上1以下の有限値）"
  }
} */
struct FactorShare {
    std::string factor;
    double share = 0.0;
};

/* {
  "責務": {
    "DecompositionConfig": "寄与の合計と損失の一致を判定する許容誤差を保持する"
  },
  "処理": [
    "許容誤差の既定値を 1e-9 とする（dataset_split の比率の許容誤差と同じ桁）"
  ],
  "フィールド": {
    "tolerance": "合計と損失の差の絶対値の上限（0以上の有限値）"
  }
} */
struct DecompositionConfig {
    double tolerance = 1e-9;
};

/* {
  "責務": {
    "total_loss_of_move": "実際に指した手の悪手の損失（後悔）を、後知恵の最善との差として求める"
  },
  "処理": [
    "minimax_regret の realized_regret で後知恵最善と実際の評価の差を求める",
    "差が負なら損失として扱えないため拒否する"
  ],
  "引数": {
    "hindsight_best_value": "その局面で後から見て最善だった評価値",
    "played_value": "実際に指した手の評価値"
  },
  "戻り値": {
    "loss": "損失（0以上の有限値）"
  },
  "副作用": [],
  "エラー": [
    "非有限の値、または差が負の場合は std::invalid_argument"
  ],
  "補足": "損失の単位は評価値（cp など）と同じ。既存の realized_regret の桁と符号規則に従う"
} */
double total_loss_of_move(double hindsight_best_value, double played_value);

/* {
  "責務": {
    "validate_decomposition": "寄与の一覧が分解の契約（非負・有限・一意な名前・合計と損失の一致）を満たすか検査する"
  },
  "処理": [
    "損失と許容誤差が有限で、損失と許容誤差が 0 以上かを確認する",
    "各寄与の名前が空でなく一意か、値が 0 以上の有限値かを確認する",
    "寄与の合計と損失の差の絶対値が許容誤差以下かを確認する"
  ],
  "引数": {
    "total_loss": "分解する損失（0以上の有限値）",
    "contributions": "要因ごとの寄与の一覧",
    "config": "許容誤差"
  },
  "戻り値": {},
  "副作用": [],
  "エラー": [
    "契約違反があれば std::invalid_argument"
  ]
} */
void validate_decomposition(double total_loss, std::span<const FactorContribution> contributions,
                            const DecompositionConfig& config);

/* {
  "責務": {
    "compute_shares": "寄与の一覧を検査し、損失全体に占める各要因の割合を求める"
  },
  "処理": [
    "validate_decomposition で契約を検査する",
    "寄与の合計で各寄与を割り、割合（非負・合計1）を入力と同じ順序で返す",
    "寄与の合計が 0 の時は割合を定義できないため空の一覧を返す"
  ],
  "引数": {
    "total_loss": "分解する損失（0以上の有限値）",
    "contributions": "要因ごとの寄与の一覧",
    "config": "許容誤差"
  },
  "戻り値": {
    "shares": "要因ごとの割合（入力と同じ順序）。寄与の合計が 0 なら空"
  },
  "副作用": [],
  "エラー": [
    "validate_decomposition と同じ条件で std::invalid_argument"
  ],
  "補足": "割合は損失ではなく寄与の合計で割るため、許容誤差の範囲内の差があっても合計は必ず1になる"
} */
std::vector<FactorShare> compute_shares(double total_loss, std::span<const FactorContribution> contributions,
                                        const DecompositionConfig& config);

} // namespace kadoka::regret_decomposition
