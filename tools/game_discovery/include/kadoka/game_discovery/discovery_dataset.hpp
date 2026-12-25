#pragma once

#include <optional>
#include <string>

namespace kadoka::game_discovery {

/* {
  "責務": {"DiscoveryRecord": "Rule Discovery dataset の1件。行動の予測と実際の feedback、食い違い、情報利得、戦略価値、モデル版を保持する"},
  "フィールド": {
    "observation": "観測。利用側が直列化した文字列（直列化の形式は仕様不足のため未定）",
    "proposed_action": "提案した行動の識別名。空は不可",
    "predicted_legal": "予測した合法性。未予測なら empty",
    "predicted_transition": "予測した遷移の要約。未予測なら empty",
    "rule_hypothesis": "使った規則の識別名",
    "confidence": "予測の確信度。0以上1以下",
    "actual_legal": "実際の feedback による合法性。未観測なら empty",
    "contradiction": "予測と実際の feedback が食い違ったか",
    "information_gain": "情報利得。有限かつ0以上",
    "strategic_value": "戦略価値。有限",
    "model_version": "モデル版の識別名。空は不可"
  },
  "補足": ["失敗した行動も捨てず、このレコードとして保存する対象にする", "保存先（dataset_registry）への登録は未実装"]
} */
struct DiscoveryRecord {
    std::string observation;
    std::string proposed_action;
    std::optional<bool> predicted_legal;
    std::string predicted_transition;
    std::string rule_hypothesis;
    double confidence = 0.0;
    std::optional<bool> actual_legal;
    bool contradiction = false;
    double information_gain = 0.0;
    double strategic_value = 0.0;
    std::string model_version;
};

/* {
  "責務": {"validate_record": "DiscoveryRecord の値の範囲と必須項目を検査する"},
  "処理": [
    "1: 提案行動とモデル版が空でないかを確認する",
    "2: 確信度が0以上1以下かを確認する",
    "3: 情報利得が有限かつ0以上か、戦略価値が有限かを確認する",
    "4: 違反があれば std::invalid_argument を送出する"
  ],
  "引数": {"record": "検査する1件"},
  "戻り値": []
} */
void validate_record(const DiscoveryRecord& record);

/* {
  "責務": {"is_contradiction": "予測した合法性と実際の feedback が食い違ったかを判定する"},
  "処理": [
    "1: 予測と feedback の両方が揃っていなければ食い違いなしとする",
    "2: 両方が揃っていれば値が異なるかを返す"
  ],
  "引数": {"predicted_legal": "予測した合法性", "actual_legal": "実際の合法性"},
  "戻り値": {"contradiction": "食い違いがあればtrue"}
} */
[[nodiscard]] bool is_contradiction(std::optional<bool> predicted_legal, std::optional<bool> actual_legal) noexcept;

} // namespace kadoka::game_discovery
