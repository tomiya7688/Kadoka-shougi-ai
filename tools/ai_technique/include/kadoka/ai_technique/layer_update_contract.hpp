#pragma once

// Raw / Integrated の2層の更新契約（型と入出力）。Issue #211。
// 更新の式は learning_updates.hpp の weighted_td0_update と ensemble_predict・ensemble_member_update だけを使い、
// ここでは式を新しく作らない。層の意味（Raw は単一の学習器、Integrated は構成要素の組）は
// doc/training/TRAINER_CONTRACT_V1.md の「Raw / Integrated の更新契約（#211）」の仮の定義に従う。
// 学習の本体（実データの読込と長時間の学習）は学習基盤（#428）に依存するため含めない。

#include "kadoka/ai_technique/learning_updates.hpp"

#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::ai_technique {

/*
{
  "責務": { "UpdateLayer": "更新契約の層（Raw の単一学習器か、Integrated の構成要素の組か）を表す列挙" },
  "処理": ["raw は単一の学習器、integrated は構成要素（component）の組を表す"],
  "補足": ["manifest の層名（raw・integrated）と同じ綴りを update_layer_name で返す", "#211 の仮の定義"]
}
*/
enum class UpdateLayer {
    raw,
    integrated,
};

/*
{
  "責務": { "update_layer_name": "更新契約の層を、manifest と同じ綴りの識別名へ変換する" },
  "処理": ["raw は \"raw\"、integrated は \"integrated\" を返す"],
  "引数": { "layer": "層" },
  "戻り値": { "name": "層の識別名（英小文字）" },
  "エラー": {},
  "副作用": {},
  "補足": ["識別名は KADOKA_BEST_MANIFEST_V1 の layer と同じ"]
}
*/
inline std::string update_layer_name(UpdateLayer layer) {
    return layer == UpdateLayer::raw ? "raw" : "integrated";
}

/*
{
  "責務": { "RawUpdateInput": "Raw 層の1件の更新の入力（単一の評価値を教師値へ近づける）" },
  "処理": ["value、target、step_size、weight をそのまま weighted_td0_update へ渡す"],
  "フィールド": {
    "value": "現在の評価値（有限）",
    "target": "教師値（有限）。teacher_target を使う",
    "step_size": "学習率。(0, 1]。既定値は持たない（呼び出し側が指定する）",
    "weight": "教師値の重み。[0, 1]。例: source_strength × confidence"
  },
  "補足": ["observed_action は学習に使わない（契約の分離に従う）"]
}
*/
struct RawUpdateInput {
    double value{0.0};
    double target{0.0};
    double step_size{0.0};
    double weight{0.0};
};

/*
{
  "責務": { "RawUpdateOutput": "Raw 層の1件の更新の出力" },
  "フィールド": { "value": "更新後の評価値" }
}
*/
struct RawUpdateOutput {
    double value{0.0};
};

/*
{
  "責務": { "raw_update": "Raw 層の評価値を、重み付きの TD(0) 更新で教師値へ近づける" },
  "処理": ["weighted_td0_update(value, target, step_size, weight) を返す", "weight が 0 なら値は変わらない"],
  "引数": { "input": "Raw 層の更新の入力" },
  "戻り値": { "output": "更新後の評価値を持つ RawUpdateOutput" },
  "エラー": { "std::invalid_argument": "値・教師値が有限でない、学習率が (0, 1] の外、重みが [0, 1] の外" },
  "副作用": {},
  "補足": ["learning_updates.hpp の式と同じ結果になる（試験で一致を確認する）"]
}
*/
inline RawUpdateOutput raw_update(const RawUpdateInput& input) {
    return RawUpdateOutput{weighted_td0_update(input.value, input.target, input.step_size, input.weight)};
}

/*
{
  "責務": { "IntegratedComponent": "Integrated 層の構成要素1つの状態（評価値と、このデータを使うかの採用）" },
  "フィールド": {
    "value": "構成要素の現在の評価値（有限）",
    "included": "このデータを構成要素が使うか（ブートストラップの採用。false なら値は変わらない）"
  }
}
*/
struct IntegratedComponent {
    double value{0.0};
    bool included{true};
};

/*
{
  "責務": { "IntegratedUpdateInput": "Integrated 層の1件の更新の入力（構成要素の組と教師値）" },
  "処理": ["components の各構成要素を、採用されたものだけ weighted_td0_update で更新する"],
  "フィールド": {
    "components": "構成要素の組（空は不可）",
    "target": "教師値（有限）。teacher_target を使う",
    "step_size": "学習率。(0, 1]。既定値は持たない",
    "weight": "教師値の重み。[0, 1]"
  }
}
*/
struct IntegratedUpdateInput {
    std::vector<IntegratedComponent> components;
    double target{0.0};
    double step_size{0.0};
    double weight{0.0};
};

/*
{
  "責務": { "IntegratedUpdateOutput": "Integrated 層の1件の更新の出力" },
  "フィールド": {
    "component_values": "更新後の各構成要素の評価値（入力と同じ順序）",
    "prediction": "更新前の構成要素の平均（統合の予測値）"
  }
}
*/
struct IntegratedUpdateOutput {
    std::vector<double> component_values;
    double prediction{0.0};
};

/*
{
  "責務": { "integrated_update": "Integrated 層の構成要素の組を、採用された構成要素だけ重み付き TD(0) で更新し、統合の予測を返す" },
  "処理": [
    "prediction = ensemble_predict(更新前の各 value) を求める",
    "included が true の構成要素は weighted_td0_update で更新する",
    "included が false の構成要素は ensemble_member_update で検査のみ行い値を変えない"
  ],
  "引数": { "input": "Integrated 層の更新の入力" },
  "戻り値": { "output": "更新後の各値と更新前の統合予測を持つ IntegratedUpdateOutput" },
  "エラー": { "std::invalid_argument": "構成要素の組が空、値・教師値が有限でない、学習率が (0, 1] の外、重みが [0, 1] の外" },
  "副作用": {},
  "補足": ["重みは全構成要素で共通に掛ける（構成要素ごとの重みは #211 の未決定事項）"]
}
*/
inline IntegratedUpdateOutput integrated_update(const IntegratedUpdateInput& input) {
    if (input.components.empty()) {
        throw std::invalid_argument("components must not be empty");
    }
    require_finite(input.weight, "weight");
    if (input.weight < 0.0 || input.weight > 1.0) {
        throw std::invalid_argument("weight must be in [0, 1]");
    }
    std::vector<double> before;
    before.reserve(input.components.size());
    for (const IntegratedComponent& component : input.components) {
        before.push_back(component.value);
    }
    IntegratedUpdateOutput output;
    output.prediction = ensemble_predict(std::span<const double>(before));
    output.component_values.reserve(input.components.size());
    for (const IntegratedComponent& component : input.components) {
        const double updated = component.included
            ? weighted_td0_update(component.value, input.target, input.step_size, input.weight)
            : ensemble_member_update(component.value, input.target, input.step_size, false);
        output.component_values.push_back(updated);
    }
    return output;
}

} // namespace kadoka::ai_technique
