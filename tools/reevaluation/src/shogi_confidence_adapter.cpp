#include "kadoka/reevaluation/shogi_confidence_adapter.hpp"

namespace kadoka::reevaluation {

/* {
  "責務": "将棋の信頼度入力を、ゲームに依存しないReevaluationEvidenceへ変換する",
  "処理": [
    "1: scorer_で信頼度と補数を計算する",
    "2: 正規化済みのengine_disagreementと根拠数を共通の形に写す",
    "3: 共通の検証を通して返す"
  ],
  "引数": {"inputs": "将棋の探索・評価由来の信頼度入力"},
  "戻り値": "共通の信頼度根拠",
  "副作用": "なし",
  "エラー": "入力が無効または根拠がない場合はstd::invalid_argument"
} */
ReevaluationEvidence ShogiConfidenceAdapter::adapt(const confidence::ConfidenceInputs& inputs) const {
    const confidence::ConfidenceResult scored = scorer_.score(inputs);
    ReevaluationEvidence evidence;
    evidence.confidence = scored.confidence;
    evidence.uncertainty = scored.uncertainty;
    evidence.engine_disagreement = inputs.engine_disagreement;
    evidence.evidence_count = scored.evidence_count;
    validate_evidence(evidence);
    return evidence;
}

} /* namespace kadoka::reevaluation */
