#include "kadoka/wec/grounding.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace kadoka::wec {

/* {
  "責務": "connect: 道具の実体を登録する",
  "引数": { "tool": "道具", "backend": "実体" },
  "戻り値": "なし",
  "副作用": "backends_ を更新する",
  "エラー": "std::invalid_argument: None の道具か空の実体"
} */
void ToolRegistryVerifier::connect(const VerificationTool tool, std::shared_ptr<ClaimVerifier> backend) {
    if (tool == VerificationTool::None || !backend)
        throw std::invalid_argument("検証道具の登録には道具と実体が必要です");
    backends_[tool] = std::move(backend);
}

/* {
  "責務": "verify: 登録された実体へ確認を振り分ける",
  "引数": { "position_key": "局面", "move": "手", "claim": "claim", "tool": "道具" },
  "戻り値": "確認結果",
  "副作用": "実体に依存する",
  "エラー": "実体が送出する例外"
} */
ClaimCheck ToolRegistryVerifier::verify(const std::string& position_key, const std::string& move, const Claim& claim,
                                        const VerificationTool tool) {
    const auto found = backends_.find(tool);
    if (found == backends_.end())
        return {claim.id, tool, ClaimStatus::Unverified, "未接続の検証道具です"};
    return found->second->verify(position_key, move, claim, tool);
}

/* {
  "責務": "to_string: 表現形式の表示名を返す",
  "引数": { "value": "表現形式" },
  "戻り値": "表示名",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string_view to_string(const RepresentationKind value) {
    switch (value) {
    case RepresentationKind::NaturalLanguage:
        return "natural_language";
    case RepresentationKind::StructuredClaims:
        return "structured_claims";
    case RepresentationKind::TacticalPredicates:
        return "tactical_predicates";
    case RepresentationKind::PrincipalVariation:
        return "principal_variation";
    case RepresentationKind::CausalGraph:
        return "causal_graph";
    case RepresentationKind::FeatureAttribution:
        return "feature_attribution";
    case RepresentationKind::LatentRationale:
        return "latent_rationale";
    case RepresentationKind::ProofCertificate:
        return "proof_certificate";
    case RepresentationKind::Hybrid:
        return "hybrid";
    }
    return "unknown";
}

/* {
  "責務": "validate_representation: 表現形式ごとの必須項目を検査する",
  "引数": { "explanation": "説明" },
  "戻り値": "問題の列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<std::string> validate_representation(const Explanation& explanation) {
    std::vector<std::string> problems = validate_explanation(explanation);
    if (explanation.cannot_justify)
        return problems;
    const auto require_that = [&](const bool present, const char* field) {
        if (!present)
            problems.push_back(std::string(to_string(explanation.representation)) + " には " + field + " が必要です");
    };
    const bool has_claims = !explanation.claims.empty();
    const bool has_evidence = !explanation.supporting_evidence.empty();
    switch (explanation.representation) {
    case RepresentationKind::NaturalLanguage:
        require_that(!explanation.text.empty(), "text");
        break;
    case RepresentationKind::StructuredClaims:
        require_that(has_claims, "claim");
        break;
    case RepresentationKind::TacticalPredicates:
        require_that(has_claims && std::all_of(explanation.claims.begin(), explanation.claims.end(),
                                               [](const Claim& claim) { return !claim.predicate.empty(); }),
                     "全claimの predicate");
        break;
    case RepresentationKind::PrincipalVariation:
        require_that(!explanation.predicted_replies.empty(), "predicted_replies");
        break;
    case RepresentationKind::CausalGraph:
    case RepresentationKind::FeatureAttribution:
    case RepresentationKind::LatentRationale:
    case RepresentationKind::ProofCertificate:
        require_that(has_evidence, "supporting_evidence");
        break;
    case RepresentationKind::Hybrid:
        require_that(has_claims && (has_evidence || !explanation.predicted_replies.empty()),
                     "claim と根拠の参照または応手");
        break;
    }
    return problems;
}

} // namespace kadoka::wec
