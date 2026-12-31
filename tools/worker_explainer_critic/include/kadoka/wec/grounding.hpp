#pragma once

/* {
  "責務": "検証道具の接続口と、説明の表現形式ごとの構造検査を提供する（Issue #332）",
  "依存": "worker_explainer_critic.hpp と標準ライブラリのみ"
} */

#include "kadoka/wec/worker_explainer_critic.hpp"

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::wec {

/* {
  "責務": "ToolRegistryVerifier: 検証道具ごとの実体を登録し、claim の確認を振り分ける",
  "処理": "登録の無い道具は Unverified を返す（未接続の道具を支持と数えない）",
  "フィールド": { "backends_": "道具ごとの実体" }
} */
class ToolRegistryVerifier final : public ClaimVerifier {
  public:
    /* {
      "責務": "connect: 道具の実体を登録する（同じ道具は置き換える）",
      "引数": { "tool": "道具", "backend": "実体" },
      "戻り値": "なし",
      "副作用": "登録表を更新する",
      "エラー": "std::invalid_argument: tool が None、または backend が空の場合"
    } */
    void connect(VerificationTool tool, std::shared_ptr<ClaimVerifier> backend);

    /* {
      "責務": "verify: 登録された実体へ確認を依頼する",
      "引数": { "position_key": "局面", "move": "手", "claim": "claim", "tool": "道具" },
      "戻り値": "確認結果。未接続なら Unverified",
      "副作用": "実体に依存する",
      "エラー": "実体が送出する例外"
    } */
    [[nodiscard]] ClaimCheck verify(const std::string& position_key, const std::string& move, const Claim& claim,
                                    VerificationTool tool) override;

  private:
    std::map<VerificationTool, std::shared_ptr<ClaimVerifier>> backends_;
};

/* {
  "責務": "to_string: 説明の表現形式の表示名を返す",
  "引数": { "value": "表現形式" },
  "戻り値": "表示名。未知の値は unknown",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string_view to_string(RepresentationKind value);

/* {
  "責務": "validate_representation: 共通形の検査に加え、表現形式が必要とする項目の有無を検査する",
  "処理": "自然言語は text、構造化claimは claim、戦術述語は全claimの predicate、PVは predicted_replies、因果グラフ・特徴量帰属・潜在根拠・証明は supporting_evidence（外部データの参照）、混合は claim と根拠の参照または応手を要求する。cannot_justify の説明は共通形だけを検査する",
  "引数": { "explanation": "検査する説明" },
  "戻り値": "問題の列。空なら整合",
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<std::string> validate_representation(const Explanation& explanation);

} // namespace kadoka::wec
