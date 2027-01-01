#pragma once

#include "kadoka/kotodama_swamp/decision.hpp"

#include <string>
#include <vector>

namespace kadoka::shogi::kotodama {

/*
{
  "責務": "ReplayReport: 再生検査の結果",
  "フィールド": { "ok": "不一致が無ければ true", "mismatches": "不一致・欠落・未確認の断定の一覧" }
}
*/
struct ReplayReport {
    bool ok{true};
    std::vector<std::string> mismatches;
};

/*
{
  "責務": "FidelityReport: 説明の忠実性(反事実)の検査結果",
  "フィールド": { "ok": "違反が無ければ true", "cited": "選択の根拠に使われた規則", "violations": "違反の一覧", "alternatives": "削除しても代替導出で結論が残った規則" }
}
*/
struct FidelityReport {
    bool ok{true};
    std::vector<std::string> cited;
    std::vector<std::string> violations;
    std::vector<std::string> alternatives;
};

/*
{
  "責務": "replay_trace: 推論器・判定器とは別実装の検査で、trace から同じ結論を再現できるか確かめる",
  "処理": "規則ハッシュ・導出1件ごとの前提と束縛・否定と例外の評価・grounded ラベル・候補の判定と最終着手を、trace の内容だけから独立に再計算する。verify_core が真なら局面からCore事実も再抽出して照合する",
  "引数": { "trace": "検査する trace", "verify_core": "Core事実を局面から再確認するか" },
  "戻り値": "不一致の一覧。trace の欠落・未確認の断定・結論の不一致を含む"
}
*/
[[nodiscard]] ReplayReport replay_trace(const DecisionTrace& trace, bool verify_core = true);

/*
{
  "責務": "counterfactual_without_rule: 規則を1つ撤回した時の結論を、trace のCore事実から再計算する",
  "引数": { "trace": "元の trace", "rule_id": "撤回する規則ID" },
  "戻り値": "撤回後の trace(候補・論証・最終着手を再計算したもの)",
  "エラー": "規則IDが無ければ std::invalid_argument"
}
*/
[[nodiscard]] DecisionTrace counterfactual_without_rule(const DecisionTrace& trace, const std::string& rule_id);

/*
{
  "責務": "check_explanation_fidelity: 規則の削除で説明の忠実性を確かめる",
  "処理": "選択の根拠として引用された規則は、削除すると選択手の記録が変わる(代替導出が残る場合を除く)。引用されていない規則は、削除しても選択手の記録が変わらない",
  "引数": { "trace": "trace" },
  "戻り値": "検査結果"
}
*/
[[nodiscard]] FidelityReport check_explanation_fidelity(const DecisionTrace& trace);

} // namespace kadoka::shogi::kotodama
