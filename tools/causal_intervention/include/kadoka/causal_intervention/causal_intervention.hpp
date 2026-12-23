#pragma once

/* {
  "責務": "[Causal Feature Intervention: 評価に使う特徴を1つずつ別の値へ置き換えたコピーを作り、介入前後の評価の差から特徴ごとの因果効果を測る純粋な部品を提供する（#265）]",
  "依存": "[標準ライブラリのみ] [評価関数は呼び出し側から EvaluationFn として注入する（実際の評価関数への接続は未実装・依存: Core / 評価関数）]"
} */

#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::causal_intervention {

/* {
  "責務": "[Feature: 局面から取り出した1つの特徴（名前と値）を表す]",
  "フィールド": "[name: 特徴の名前（空は不可・1つの FeatureVector 内で一意）] [value: 特徴の値（有限値のみ）]"
} */
struct Feature {
    std::string name;
    double value = 0.0;
};

/* {
  "責務": "[FeatureVector: 1つの局面の特徴の並び。並び順は決定的な比較と出力のために保つ]",
  "補足": "[名前の一意性と値の有限性は apply_intervention と measure_causal_effects が検証する]"
} */
using FeatureVector = std::vector<Feature>;

/* {
  "責務": "[Intervention: 1つの特徴だけを指定した値へ置き換える操作を表す]",
  "フィールド": "[feature: 操作する特徴の名前（基準の FeatureVector に存在すること）] [value: 置き換える後の値（有限値のみ）]"
} */
struct Intervention {
    std::string feature;
    double value = 0.0;
};

/* {
  "責務": "[InterventionPlan: 1つの特徴に対して試す介入値の一覧を表す]",
  "フィールド": "[feature: 操作する特徴の名前] [values: 試す介入値の一覧（空は不可・各値は有限値）]"
} */
struct InterventionPlan {
    std::string feature;
    std::vector<double> values;
};

/* {
  "責務": "[CausalEffect: 1つの特徴について、介入で評価がどれだけ動いたかを集計した結果を表す]",
  "フィールド": "[feature: 特徴の名前] [sample_count: 集計した介入の回数] [mean_abs_delta: 介入前後の評価の差の絶対値の平均（0以上）] [max_abs_delta: 同じ差の絶対値の最大（0以上）]",
  "補足": "[差の向きは集計に使わない。判断がどれだけ変わるかを測るため絶対値で比べる]"
} */
struct CausalEffect {
    std::string feature;
    std::size_t sample_count = 0;
    double mean_abs_delta = 0.0;
    double max_abs_delta = 0.0;
};

/* {
  "責務": "[EvaluationFn: 特徴の並びから評価値（有限値）を返す差し替え可能な評価関数の型]",
  "補足": "[本モジュールは評価関数を持たない。実際の評価関数への接続は未実装（依存: Core / 評価関数）]"
} */
using EvaluationFn = std::function<double(const FeatureVector&)>;

/* {
  "責務": "[apply_intervention: 指定した特徴だけを新しい値にしたコピーを作る。基準の並びは変えない]",
  "処理": "[1: 基準の並びの名前の空・重複・非有限値を検査する] [2: 介入先の特徴を名前で探す] [3: 値を置き換えたコピーを作る]",
  "引数": "[base: 基準の特徴の並び] [intervention: 置き換える特徴と値]",
  "戻り値": "[intervened: 指定の特徴だけ値が変わったコピー。並び順は base と同じ]",
  "副作用": "[なし]",
  "エラー": "[名前が空・重複、値が非有限、介入先が存在しない場合は std::invalid_argument]"
} */
[[nodiscard]] FeatureVector apply_intervention(const FeatureVector& base, const Intervention& intervention);

/* {
  "責務": "[intervention_delta: 1回の介入の前後で評価がどれだけ変わったかを返す]",
  "処理": "[1: 基準の局面を評価する] [2: 介入後の局面を評価する] [3: 介入後から基準を引く]",
  "引数": "[base: 基準の特徴の並び] [intervention: 置き換える特徴と値] [evaluate: 評価関数]",
  "戻り値": "[delta: 介入後の評価 - 基準の評価（有限値）]",
  "副作用": "[評価関数を2回呼ぶ]",
  "エラー": "[評価関数が空、評価値または差が非有限、または apply_intervention が失敗する場合は std::invalid_argument]"
} */
[[nodiscard]] double intervention_delta(const FeatureVector& base, const Intervention& intervention,
                                        const EvaluationFn& evaluate);

/* {
  "責務": "[measure_causal_effects: 特徴ごとに試す介入値の評価の差を集計し、特徴ごとの因果効果（平均と最大）を返す]",
  "処理": "[1: 評価関数と計画を検査する（空の値・特徴名の重複を拒否する）] [2: 基準の評価を1回だけ求める] [3: 計画の特徴と値ごとに介入後の評価の差を求める] [4: 特徴ごとに差の絶対値の平均と最大を集計する]",
  "引数": "[base: 基準の特徴の並び] [plans: 特徴ごとの介入値の一覧（特徴名は重複不可）] [evaluate: 評価関数]",
  "戻り値": "[effects: 計画と同じ順の因果効果の一覧]",
  "副作用": "[評価関数を 1 + 介入の総数 回呼ぶ]",
  "エラー": "[評価関数が空、計画が空または特徴名が重複、値が空、評価値が非有限、または介入が失敗する場合は std::invalid_argument]"
} */
[[nodiscard]] std::vector<CausalEffect> measure_causal_effects(const FeatureVector& base,
                                                               std::span<const InterventionPlan> plans,
                                                               const EvaluationFn& evaluate);

} // namespace kadoka::causal_intervention
