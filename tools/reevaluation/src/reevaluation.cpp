#include "kadoka/reevaluation/reevaluation.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

/* {
  "責務": "文字列の必須項目が空でないことを検査する",
  "処理": ["1: 空文字なら例外を送出する"],
  "引数": {"value": "検査する文字列", "name": "エラーへ含める項目名"},
  "戻り値": "なし",
  "エラー": "空文字ならstd::invalid_argument"
} */
void require_text(const std::string& value, const std::string_view name) {
    if (value.empty())
        throw std::invalid_argument(std::string(name) + " must not be empty");
}

/* {
  "責務": "値が有限な[0,1]内であることを検査する",
  "処理": ["1: 非有限または範囲外なら例外を送出する"],
  "引数": {"value": "検査する値", "name": "エラーへ含める項目名"},
  "戻り値": "なし",
  "エラー": "範囲外または非有限ならstd::invalid_argument"
} */
void require_unit(const double value, const std::string_view name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be within [0, 1]");
}

} /* namespace */

namespace kadoka::reevaluation {

/* {
  "責務": "SampleKeyの必須項目が空でないことを検証する",
  "処理": ["1: 4項目が空でないか順に確かめる"],
  "引数": {"key": "検証する識別子"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "空の項目があればstd::invalid_argument"
} */
void validate_sample_key(const SampleKey& key) {
    require_text(key.game, "game");
    require_text(key.dataset_id, "dataset_id");
    require_text(key.dataset_revision, "dataset_revision");
    require_text(key.sample_id, "sample_id");
}

/* {
  "責務": "信頼度根拠が範囲と整合性を満たすことを検証する",
  "処理": [
    "1: confidence・uncertaintyを有限な[0,1]内で検査する",
    "2: 両者の和が1に対して1e-12以内か確かめる",
    "3: engine_disagreementが提供されていれば範囲を検査する",
    "4: evidence_countが1以上か確かめる"
  ],
  "引数": {"evidence": "検証する信頼度根拠"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外・非有限・整合しない値があればstd::invalid_argument"
} */
void validate_evidence(const ReevaluationEvidence& evidence) {
    require_unit(evidence.confidence, "confidence");
    require_unit(evidence.uncertainty, "uncertainty");
    if (std::abs(evidence.confidence + evidence.uncertainty - 1.0) > 1e-12)
        throw std::invalid_argument("confidence and uncertainty must sum to 1");
    if (evidence.engine_disagreement)
        require_unit(*evidence.engine_disagreement, "engine_disagreement");
    if (evidence.evidence_count == 0)
        throw std::invalid_argument("evidence_count must be at least 1");
}

/* {
  "責務": "再評価依頼が契約を満たすことを検証する",
  "処理": [
    "1: SampleKeyを検証する",
    "2: 信頼度根拠を検証する",
    "3: priorityを有限な[0,1]内で検査する",
    "4: evaluator_idsが1件以上で、空文字や重複がないか確かめる"
  ],
  "引数": {"request": "検証する依頼"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "契約違反があればstd::invalid_argument"
} */
void validate_request(const ReevaluationRequest& request) {
    validate_sample_key(request.key);
    validate_evidence(request.evidence);
    require_unit(request.priority, "priority");
    if (request.evaluator_ids.empty())
        throw std::invalid_argument("evaluator_ids must contain at least one evaluator");
    std::set<std::string> seen;
    for (const std::string& evaluator_id : request.evaluator_ids) {
        require_text(evaluator_id, "evaluator_id");
        if (!seen.insert(evaluator_id).second)
            throw std::invalid_argument("evaluator_ids must be unique");
    }
}

/* {
  "責務": "信頼度の補数と評価器間の不一致の重みを検証して優先度計算器を作る",
  "処理": [
    "1: 両重みが有限かつ0以上か確かめる",
    "2: 両重みの和が有限で正か確かめる",
    "3: 検証済みの重みを保持する"
  ],
  "引数": {
    "uncertainty_weight": "信頼度の補数の重み",
    "disagreement_weight": "評価器間の不一致の重み"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "無効な重みがあればstd::invalid_argument"
} */
WeightedReevaluationPriority::WeightedReevaluationPriority(const double uncertainty_weight,
                                                           const double disagreement_weight)
    : uncertainty_weight_(uncertainty_weight), disagreement_weight_(disagreement_weight) {
    if (!std::isfinite(uncertainty_weight_) || !std::isfinite(disagreement_weight_) || uncertainty_weight_ < 0.0 ||
        disagreement_weight_ < 0.0)
        throw std::invalid_argument("priority weights must be finite and nonnegative");
    const double total = uncertainty_weight_ + disagreement_weight_;
    if (!std::isfinite(total) || total <= 0.0)
        throw std::invalid_argument("priority weights must have a finite positive sum");
}

/* {
  "責務": "重み付き平均で0から1の優先度を計算する",
  "処理": [
    "1: 信頼度根拠を検証する",
    "2: 不一致の未提供を0として重み付き平均を計算する",
    "3: 0から1に収めて返す"
  ],
  "引数": {"evidence": "優先度の元になる信頼度根拠"},
  "戻り値": "0から1の優先度",
  "副作用": "なし",
  "エラー": "根拠が無効ならstd::invalid_argument"
} */
double WeightedReevaluationPriority::priority(const ReevaluationEvidence& evidence) const {
    validate_evidence(evidence);
    const double disagreement = evidence.engine_disagreement.value_or(0.0);
    const double weighted = uncertainty_weight_ * evidence.uncertainty + disagreement_weight_ * disagreement;
    const double value = weighted / (uncertainty_weight_ + disagreement_weight_);
    return std::clamp(value, 0.0, 1.0);
}

} /* namespace kadoka::reevaluation */
