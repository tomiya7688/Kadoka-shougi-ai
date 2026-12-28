#pragma once

// {
//   責務: [Successor Features と GPI（Generalized Policy Improvement）の価値計算・逐次更新・転移評価を提供する（Issue #259）。特徴量抽出と Engine 接続は含まない（#493 候補33・#258）],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <optional>
#include <vector>

namespace kadoka::pure_successor_features {

/* {
  "責務": { "FeatureVector": "後継特徴量 ψ と課題重み w を表す実数ベクトル" },
  "補足": ["要素はすべて有限値でなければならない（検査は各関数で行う）"]
} */
using FeatureVector = std::vector<double>;

/* {
  "責務": { "GpiChoice": "GPI で選んだ行動と、その根拠（方策番号・価値）を保持する" },
  "フィールド": {
    "action_index": "選ばれた行動の番号（行動列の添字）",
    "policy_index": "価値を最大にした方策の番号（方策列の添字）",
    "value": "選ばれた組の価値 w · ψ"
  },
  "補足": ["同点は行動番号が小さい方を選び、同じ行動なら方策番号が小さい方を選ぶ"]
} */
struct GpiChoice {
    std::size_t action_index = 0;
    std::size_t policy_index = 0;
    double value = 0.0;
};

/* {
  "責務": { "task_value": "後継特徴量 ψ と課題重み w の内積を、その課題での価値として返す" },
  "処理": [
    "ψ と w が空でなく、次元が等しいことを確認する",
    "両方の全要素が有限であることを確認する",
    "要素ごとの積を先頭から順に加算する"
  ],
  "引数": {
    "successor_feature": "後継特徴量 ψ(s,a)",
    "task_weight": "課題重み w（報酬の係数）"
  },
  "戻り値": { "value": "内積 w · ψ" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "ψ か w が空、次元が違う、非有限の要素を含む、または内積が桁あふれする" }
} */
double task_value(const FeatureVector& successor_feature, const FeatureVector& task_weight);

/* {
  "責務": { "select_gpi_action": "複数方策の後継特徴量から、課題重みのもとで価値が最大の行動と方策を選ぶ（GPI）" },
  "処理": [
    "方策が1つ以上あり、各方策の行動数が等しく1以上であることを確認する",
    "全 ψ と w が同じ次元で、全要素が有限であることを確認する",
    "行動を番号順、各行動の中で方策を番号順に走査し、task_value が厳密に大きい組だけで更新する"
  ],
  "引数": {
    "successor_features_by_policy": "[方策][行動] の順に並んだ後継特徴量 ψ^{π_i}(s,a)",
    "task_weight": "課題重み w（報酬の係数）"
  },
  "戻り値": { "choice": "選ばれた行動番号・方策番号・価値" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "方策または行動が空、行動数が方策間で揃わない、次元が違う、または非有限の要素を含む" },
  "補足": [
    "同点は行動番号が小さい方、同じ行動なら方策番号が小さい方を選ぶ（決定的な順）",
    "価値の比較は浮動小数の厳密な比較で行う。近似の許容差は設けない",
    "特徴量抽出と Core の合法手との接続は本関数の責務ではない（未接続: #493 候補33）"
  ]
} */
GpiChoice select_gpi_action(const std::vector<std::vector<FeatureVector>>& successor_features_by_policy,
                            const FeatureVector& task_weight);

/* {
  "責務": { "StateFeatures": "1局面分の後継特徴量を [方策][行動] の順で保持する" }
} */
using StateFeatures = std::vector<std::vector<FeatureVector>>;

/* {
  "責務": { "FeatureSchema": "特徴量を、ゲーム間で意味が共通の抽象部分と、ゲーム固有部分に分ける境界を表す" },
  "フィールド": {
    "abstract_dimension": "先頭に並ぶ抽象特徴量の数",
    "game_specific_dimension": "抽象部分の後ろに並ぶゲーム固有特徴量の数"
  }
} */
struct FeatureSchema {
    std::size_t abstract_dimension = 0;
    std::size_t game_specific_dimension = 0;
};

/* {
  "責務": { "TransferReport": "抽象部分の重みだけで行動を選んだ時の、全重みでの選択との差を保持する" },
  "フィールド": {
    "agreement_rate": "全重みと同じ行動を選んだ局面の割合（0以上1以下）",
    "mean_regret": "全重みで測った価値の損失の局面平均（0以上）"
  }
} */
struct TransferReport {
    double agreement_rate = 0.0;
    double mean_regret = 0.0;
};

/* {
  "責務": { "update_successor_feature": "1遷移の TD 誤差で後継特徴量 ψ を更新する" },
  "処理": ["ψ + α (φ + γ ψ' − ψ) を要素ごとに計算する。終端では ψ' の項を加えない"],
  "引数": {
    "successor_feature": "更新前の ψ(s,a)",
    "feature": "遷移で観測した特徴量 φ",
    "next_successor_feature": "評価対象の方策が次に選ぶ組の ψ(s',a')。終端なら std::nullopt",
    "discount": "割引率 γ（0以上1以下）",
    "step_size": "学習率 α（0より大きく1以下）"
  },
  "戻り値": { "updated": "更新後の ψ" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "空、次元違い、非有限値、γ か α が範囲外、または結果が桁あふれする" }
} */
FeatureVector update_successor_feature(const FeatureVector& successor_feature, const FeatureVector& feature,
                                       const std::optional<FeatureVector>& next_successor_feature, double discount,
                                       double step_size);

/* {
  "責務": { "update_task_weight": "観測した報酬 r から課題重み w を推定する（r ≈ w · φ の二乗誤差の逐次更新）" },
  "処理": ["w + α (r − w · φ) φ を要素ごとに計算する"],
  "引数": {
    "task_weight": "更新前の w",
    "feature": "遷移で観測した特徴量 φ",
    "reward": "観測した報酬 r",
    "step_size": "学習率 α（0より大きく1以下）"
  },
  "戻り値": { "updated": "更新後の w" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "空、次元違い、非有限値、α が範囲外、または結果が桁あふれする" }
} */
FeatureVector update_task_weight(const FeatureVector& task_weight, const FeatureVector& feature, double reward,
                                 double step_size);

/* {
  "責務": { "transfer_task_weight": "抽象部分の重みを別ゲームの特徴量の形へ移す" },
  "処理": ["抽象部分を写し、移し先のゲーム固有部分は 0 にする"],
  "引数": {
    "source_weight": "移し元の w（抽象部分、ゲーム固有部分の順）",
    "source_schema": "移し元の境界",
    "target_schema": "移し先の境界"
  },
  "戻り値": { "weight": "移し先の次元を持つ w" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "抽象部分の数が0か両者で違う、w の次元が移し元と違う、または非有限の要素を含む" }
} */
FeatureVector transfer_task_weight(const FeatureVector& source_weight, const FeatureSchema& source_schema,
                                   const FeatureSchema& target_schema);

/* {
  "責務": { "choose_actions": "同じ後継特徴量の表に1つの課題重みを適用し、局面ごとの GPI の行動を返す（重み違いの方策の生成）" },
  "処理": ["局面を順に select_gpi_action へ渡す"],
  "引数": { "states": "局面ごとの後継特徴量", "task_weight": "style・risk・tempo などを反映した w" },
  "戻り値": { "actions": "局面と同じ順の行動番号" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "局面が空、または select_gpi_action が拒否する入力" }
} */
std::vector<std::size_t> choose_actions(const std::vector<StateFeatures>& states, const FeatureVector& task_weight);

/* {
  "責務": { "action_disagreement_rate": "2つの方策の行動列が食い違う割合を、方策の多様性の指標として返す" },
  "処理": ["同じ位置の行動番号を比べ、違う数を局面数で割る"],
  "引数": { "first": "方策Aの行動列", "second": "方策Bの行動列" },
  "戻り値": { "rate": "0（同じ）以上1（全局面で違う）以下" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "行動列が空、または長さが違う" }
} */
double action_disagreement_rate(const std::vector<std::size_t>& first, const std::vector<std::size_t>& second);

/* {
  "責務": { "evaluate_transfer": "ゲーム固有部分の重みを捨てた時の行動の一致率と損失で、転移の可能性を測る" },
  "処理": [
    "transfer_task_weight でゲーム固有部分を 0 にした重みを作る",
    "局面ごとに全重みの GPI と抽象重みの GPI の行動を比べる",
    "抽象重みで選んだ行動の価値を全重みで測り直し、最良値との差を平均する"
  ],
  "引数": { "states": "局面ごとの後継特徴量", "task_weight": "全重み w", "schema": "特徴量の境界" },
  "戻り値": { "report": "一致率と平均損失" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "局面が空、境界と w の次元が合わない、または select_gpi_action が拒否する入力" }
} */
TransferReport evaluate_transfer(const std::vector<StateFeatures>& states, const FeatureVector& task_weight,
                                 const FeatureSchema& schema);

} // namespace kadoka::pure_successor_features
