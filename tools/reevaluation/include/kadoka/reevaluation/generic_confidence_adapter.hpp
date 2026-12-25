#pragma once

#include "kadoka/reevaluation/reevaluation.hpp"

#include <optional>
#include <vector>

namespace kadoka::reevaluation {

/* {
  "責務": "勝敗以外の得点を持つゲーム（例: Tetris）の信頼度入力を、ゲーム非依存の数値だけで表す",
  "フィールド": {
    "best_score": "最良候補の得点（有限）",
    "runner_up_score": "次点候補の得点（有限）。best_scoreより小さくても、差の絶対値を使う",
    "margin_scale": "差を0から1へ写す尺度（正の有限値）。既定値1.0は#212の仮の値",
    "engine_disagreement": "評価器間の不一致（0から1）。未提供はnullopt"
  },
  "補足": "盤面からの特徴量の抽出はゲームごとの実装（依存: #217）が担う。本型は抽出後の数値だけを受け取る"
} */
struct ScoreMarginConfidenceInputs {
    double best_score = 0.0;
    double runner_up_score = 0.0;
    double margin_scale = 1.0; /* #212 仮の既定値。得点の単位が決まるまでの尺度（退けた案は設計書を参照） */
    std::optional<double> engine_disagreement;
};

/* {
  "責務": "確率と隠れ情報を持つゲーム（例: Mahjong）の信頼度入力を、ゲーム非依存の数値だけで表す",
  "フィールド": {
    "outcome_probabilities": "隠れ状態や結果の確率分布。各値は0から1、和は1（許容誤差1e-9）、要素数は2以上",
    "engine_disagreement": "評価器間の不一致（0から1）。未提供はnullopt"
  },
  "補足": "確率分布の作成（依存: 麻雀ゲームの隠れ情報の定義）はゲームごとの実装が担う。本型は分布だけを受け取る"
} */
struct ProbabilityConfidenceInputs {
    std::vector<double> outcome_probabilities;
    std::optional<double> engine_disagreement;
};

/* {
  "責務": "得点の差を信頼度へ写す、勝敗以外の得点を持つゲーム向けのadapterを提供する",
  "処理": [
    "1: 得点と尺度を検証する",
    "2: 差の絶対値を尺度で割り、差/(差+尺度)を信頼度とする",
    "3: 補数と根拠数（差と不一致の提供数）を共通の形に写し、共通の検証を通す"
  ],
  "フィールド": {},
  "補足": "差が0なら信頼度0、差が大きいほど1へ近づく。単調非減少で、値は[0,1)に収まる"
} */
class ScoreMarginConfidenceAdapter final : public ConfidenceAdapter<ScoreMarginConfidenceInputs> {
  public:
    /* {
      "責務": "得点の差から共通の信頼度根拠を作る",
      "処理": [
        "1: 得点・尺度を検証する",
        "2: 差の絶対値から信頼度を計算する",
        "3: 共通の根拠へ写して検証し返す"
      ],
      "引数": {"sample": "得点と任意の不一致を含む信頼度入力"},
      "戻り値": "共通の信頼度根拠",
      "副作用": "なし",
      "エラー": "得点が非有限、尺度が正でない、不一致が[0,1]外ならstd::invalid_argument"
    } */
    [[nodiscard]] ReevaluationEvidence adapt(const ScoreMarginConfidenceInputs& sample) const override;
};

/* {
  "責務": "確率分布のエントロピーから信頼度を求める、確率と隠れ情報を持つゲーム向けのadapterを提供する",
  "処理": [
    "1: 確率分布を検証する",
    "2: 正規化したエントロピーを求め、1から引いたものを信頼度とする",
    "3: 補数と根拠数（分布の要素数）を共通の形に写し、共通の検証を通す"
  ],
  "フィールド": {},
  "補足": "分布が一点に集中すると信頼度1、一様分布では0。要素数Kで正規化するため、log Kで割る"
} */
class ProbabilityConfidenceAdapter final : public ConfidenceAdapter<ProbabilityConfidenceInputs> {
  public:
    /* {
      "責務": "確率分布から共通の信頼度根拠を作る",
      "処理": [
        "1: 確率分布と不一致を検証する",
        "2: 正規化エントロピーを計算し、信頼度を1からの補数で求める",
        "3: 共通の根拠へ写して検証し返す"
      ],
      "引数": {"sample": "確率分布と任意の不一致を含む信頼度入力"},
      "戻り値": "共通の信頼度根拠",
      "副作用": "なし",
      "エラー": "分布が無効（要素数不足・範囲外・非有限・和が1でない）ならstd::invalid_argument"
    } */
    [[nodiscard]] ReevaluationEvidence adapt(const ProbabilityConfidenceInputs& sample) const override;
};

} /* namespace kadoka::reevaluation */
