#pragma once

#include "kadoka/confidence/confidence_scorer.hpp"
#include "kadoka/reevaluation/reevaluation.hpp"

namespace kadoka::reevaluation {

/* {
  "責務": "将棋の信頼度入力を、ゲームに依存しないReevaluationEvidenceへ変換する",
  "処理": [
    "1: DefaultConfidenceScorerで信頼度と補数を計算する",
    "2: 正規化済みのengine_disagreementを保持して共通の根拠へ写す"
  ],
  "フィールド": {
    "scorer_": "v1の既定の信頼度計算器。入力を保持したまま集約する"
  },
  "補足": "source_ratingは信頼度へ加算せず、変換後の根拠にも含めない"
} */
class ShogiConfidenceAdapter final : public ConfidenceAdapter<confidence::ConfidenceInputs> {
  public:
    /* {
      "責務": "将棋の信頼度入力を共通の信頼度根拠へ変換する",
      "処理": [
        "1: scorer_で信頼度を計算する",
        "2: 信頼度・補数・engine_disagreement・根拠数を共通の形に写す",
        "3: 共通の検証を通して返す"
      ],
      "引数": {"inputs": "将棋の探索・評価由来の信頼度入力"},
      "戻り値": "共通の信頼度根拠",
      "副作用": "なし",
      "エラー": "入力が無効または根拠がない場合はstd::invalid_argument"
    } */
    [[nodiscard]] ReevaluationEvidence adapt(const confidence::ConfidenceInputs& inputs) const override;

  private:
    confidence::DefaultConfidenceScorer scorer_;
};

} /* namespace kadoka::reevaluation */
