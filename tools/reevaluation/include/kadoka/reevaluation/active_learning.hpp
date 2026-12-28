#pragma once

#include "kadoka/reevaluation/reevaluation.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kadoka::reevaluation {

/* {
  "責務": "評価器が選んだ行動のばらつき（ensemble disagreement）を0から1で計算する",
  "処理": [
    "1: 行動が2件以上で空文字がないか確かめる",
    "2: 全ての評価器の組のうち、行動が異なる組の割合を返す"
  ],
  "引数": {"actions": "評価器ごとの行動の文字列表現（ゲーム固有の表記でよい）"},
  "戻り値": "全員一致なら0、全員が異なれば1",
  "副作用": "なし",
  "エラー": "2件未満または空文字があればstd::invalid_argument"
} */
[[nodiscard]] double action_disagreement(std::span<const std::string> actions);

/* {
  "責務": "出典ratingから学習サンプルの重みを計算する（source-rating weighting）",
  "処理": [
    "1: 両ratingが有限か確かめる",
    "2: 基準ratingに対するElo期待勝率を返す"
  ],
  "引数": {"source_rating": "出典個体のrating", "reference_rating": "比較基準のrating（呼び出し側が指定）"},
  "戻り値": "0から1の重み。基準と同じなら0.5",
  "副作用": "なし",
  "エラー": "非有限ならstd::invalid_argument",
  "補足": "信頼度には加算せず、学習時のサンプル重みとしてだけ使う"
} */
[[nodiscard]] double source_rating_weight(double source_rating, double reference_rating);

/* {
  "責務": "優先度の高い依頼を難例として選ぶ（hard-example mining）",
  "処理": [
    "1: 全依頼を検証する",
    "2: 優先度の降順、同点はSampleKeyの辞書順に並べる",
    "3: 先頭からcount件の元配列indexを返す"
  ],
  "引数": {"requests": "候補の再評価依頼", "count": "最大選択数"},
  "戻り値": "選んだ依頼の元配列index。候補が足りなければ全件",
  "副作用": "なし",
  "エラー": "契約違反の依頼または同一SampleKeyの重複があればstd::invalid_argument"
} */
[[nodiscard]] std::vector<std::size_t> select_hard_examples(std::span<const ReevaluationRequest> requests,
                                                            std::size_t count);

/* {
  "責務": "勝敗以外の得点で手を比べるゲーム（Tetris・Othello・Chessなど）の信頼度入力を保持する",
  "フィールド": {
    "best_score": "最善候補の得点（大きいほど良い）",
    "second_score": "次点候補の得点",
    "worst_score": "最悪候補の得点"
  }
} */
struct ScoreMarginSample {
    double best_score = 0.0;
    double second_score = 0.0;
    double worst_score = 0.0;
};

/* {
  "責務": "最善と次点の差が候補全体の得点幅に占める割合を信頼度にする",
  "処理": ["1: 得点を検証する", "2: 割合を計算し、共通の根拠として返す"],
  "フィールド": {},
  "補足": "得点の単位に依存しない。全候補が同点なら信頼度0"
} */
class ScoreMarginConfidenceAdapter final : public ConfidenceAdapter<ScoreMarginSample> {
  public:
    /* {
      "責務": "得点差を共通の信頼度根拠へ変換する",
      "処理": ["1: 有限性とbest>=second>=worstを確かめる", "2: (best-second)/(best-worst)を信頼度にする"],
      "引数": {"sample": "候補の得点"},
      "戻り値": "根拠数1の共通の信頼度根拠",
      "副作用": "なし",
      "エラー": "非有限、順序違反、得点幅の非有限はstd::invalid_argument"
    } */
    [[nodiscard]] ReevaluationEvidence adapt(const ScoreMarginSample& sample) const override;
};

/* {
  "責務": "隠れ情報や確率を持つゲーム（Mahjongなど）の信頼度入力を保持する",
  "フィールド": {
    "sampled_worlds": "隠れ情報を仮定して試した局面の数（1以上）",
    "agreeing_worlds": "そのうち選んだ行動が最善だった局面の数"
  }
} */
struct DeterminizationSample {
    std::size_t sampled_worlds = 0;
    std::size_t agreeing_worlds = 0;
};

/* {
  "責務": "仮定した局面のうち選択行動が最善だった割合を信頼度にする",
  "処理": ["1: 件数を検証する", "2: 継起の法則で割合を推定して返す"],
  "フィールド": {},
  "補足": "標本が少ないほど0.5へ寄る。調整用の定数はない"
} */
class DeterminizationConfidenceAdapter final : public ConfidenceAdapter<DeterminizationSample> {
  public:
    /* {
      "責務": "一致数を共通の信頼度根拠へ変換する",
      "処理": ["1: 件数の範囲を確かめる", "2: (agreeing+1)/(sampled+2)を信頼度にする"],
      "引数": {"sample": "仮定した局面の集計"},
      "戻り値": "根拠数1の共通の信頼度根拠",
      "副作用": "なし",
      "エラー": "sampledが0、またはagreeingがsampledを超える場合はstd::invalid_argument"
    } */
    [[nodiscard]] ReevaluationEvidence adapt(const DeterminizationSample& sample) const override;
};

} /* namespace kadoka::reevaluation */
