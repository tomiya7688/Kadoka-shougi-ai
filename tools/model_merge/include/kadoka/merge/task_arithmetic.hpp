#pragma once

/*
{
  "責務": "同一 base 由来の specialist 重みから、タスクベクトル（微調整後と基礎の差）を作り、スカラー倍して加算する統合の純粋部分を提供する。実際の重みの読み書きと統合後の評価は含まない（依存: 学習基盤。#253）",
  "依存": ["標準ライブラリのみ"]
}
*/

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::merge {

/*
{
  "責務": { "Tensor": "名前・形状・平坦化した値を1つの重みテンソルとして保持する" },
  "フィールド": {
    "name": "テンソル名。WeightSet 内で一意であること",
    "shape": "各次元の大きさ。空なら要素数1のスカラー扱い",
    "values": "行優先で平坦化した要素値。要素数は shape の積と一致すること"
  },
  "補足": ["値の型は float 固定（#253 で重みの精度は未確定。学習基盤の型に合わせる時に見直す）"]
}
*/
struct Tensor {
    std::string name;
    std::vector<std::size_t> shape;
    std::vector<float> values;
};

/*
{
  "責務": { "WeightSet": "名前順ではなく宣言順に並んだテンソル列で、1つのモデルの重み全体を表す" },
  "補足": ["テンソルの並びは基礎モデルと微調整後モデルで同じでなければならない（make_task_vector で検査する）"]
}
*/
using WeightSet = std::vector<Tensor>;

/*
{
  "責務": { "CoefficientLimits": "統合係数の許容範囲を保持する" },
  "フィールド": {
    "min": "係数の下限（この値を含む）",
    "max": "係数の上限（この値を含む）"
  },
  "補足": [
    "既定値は [-1.0, 1.0]。範囲の確定値は #253 の本文に無いため、暫定の既定値として扱い、学習基盤との接続時に見直す",
    "負の係数は、タスクの効果を打ち消す用途（忘却側）として許す"
  ]
}
*/
struct CoefficientLimits {
    double min = -1.0;
    double max = 1.0;
};

/*
{
  "責務": { "validate_weight_set": "WeightSet の内部整合（テンソル名の一意性・形状と要素数の一致）を検査する" },
  "処理": ["テンソル名が空でなく重複しないことを確かめる", "形状の積と values の要素数が一致することを確かめる"],
  "引数": { "weights": "検査する重み全体" },
  "戻り値": { "なし": "問題が無ければ何もしない" },
  "エラー": { "std::invalid_argument": "テンソル名の重複・空、または要素数と形状の不一致" },
  "副作用": ["なし"]
}
*/
void validate_weight_set(const WeightSet& weights);

/*
{
  "責務": { "make_task_vector": "微調整後モデルと基礎モデルの差からタスクベクトルを作る" },
  "処理": [
    "両者の内部整合を検査する",
    "テンソル名・順序・形状が一致することを確かめる",
    "各要素について finetuned - base を計算する"
  ],
  "引数": {
    "finetuned": "微調整後の重み",
    "base": "基礎モデルの重み（finetuned と同じ構造であること）"
  },
  "戻り値": { "task_vector": "finetuned - base の要素ごとの差。構造は base と同じ" },
  "エラー": { "std::invalid_argument": "テンソル数・名前・形状・要素数のいずれかが一致しない" },
  "副作用": ["なし"],
  "補足": ["同じ重みから作ったタスクベクトルは全要素が0になる"]
}
*/
WeightSet make_task_vector(const WeightSet& finetuned, const WeightSet& base);

/*
{
  "責務": { "validate_coefficients": "統合係数の個数・有限性・範囲を検査する（形状の検査を含む）" },
  "処理": [
    "係数の個数がタスクベクトルの個数と一致することを確かめる",
    "各係数が有限な値（NaN と無限大を除く）であることを確かめる",
    "各係数が limits の範囲内（両端を含む）であることを確かめる"
  ],
  "引数": {
    "coefficients": "各タスクベクトルに掛ける係数",
    "task_vector_count": "統合に使うタスクベクトルの個数",
    "limits": "許容する係数の範囲"
  },
  "戻り値": { "なし": "問題が無ければ何もしない" },
  "エラー": {
    "std::invalid_argument": "個数の不一致、NaN・無限大、範囲外、または limits.min が limits.max より大きい"
  },
  "副作用": ["なし"]
}
*/
void validate_coefficients(const std::vector<double>& coefficients, std::size_t task_vector_count,
                           const CoefficientLimits& limits = {});

/*
{
  "責務": { "merge_task_vectors": "基礎モデルに各タスクベクトルを係数倍して加算し、統合後の重みを作る（base + Σ c_i * τ_i）" },
  "処理": [
    "係数を validate_coefficients で検査する",
    "各タスクベクトルが base と同じ構造であることを確かめる",
    "base の各要素に係数倍したタスクベクトルの値を加算する。途中計算は double で行い、結果を float に戻す"
  ],
  "引数": {
    "base": "基礎モデルの重み",
    "task_vectors": "make_task_vector で作ったタスクベクトルの列",
    "coefficients": "task_vectors と同じ順に並んだ係数",
    "limits": "係数の許容範囲"
  },
  "戻り値": { "merged": "統合後の重み。構造は base と同じ" },
  "エラー": { "std::invalid_argument": "係数の検査に失敗した時、または構造の不一致" },
  "副作用": ["なし。入力の重みは変更しない"],
  "補足": [
    "係数がすべて0なら base と同じ重みを返す",
    "統合後の評価と各 specialist の再評価（破壊的干渉の検出）は本関数に含まない（未実装。依存: 学習基盤。#253）"
  ]
}
*/
WeightSet merge_task_vectors(const WeightSet& base, const std::vector<WeightSet>& task_vectors,
                             const std::vector<double>& coefficients, const CoefficientLimits& limits = {});

} // namespace kadoka::merge
