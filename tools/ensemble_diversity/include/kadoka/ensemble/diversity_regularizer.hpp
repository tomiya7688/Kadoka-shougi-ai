#ifndef KADOKA_ENSEMBLE_DIVERSITY_REGULARIZER_HPP
#define KADOKA_ENSEMBLE_DIVERSITY_REGULARIZER_HPP

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::ensemble {

/*
{
  "責務": {
    "DiversityRegularizerOptions": "多様性報酬の係数を保持する"
  },
  "フィールド": {
    "coefficient": "多様性報酬の係数。0以上1以下の有限値でなければならない。既定値0は正則化なし"
  },
  "補足": [
    "既定値0は、多様性を損失へ加えない安全側の設定である",
    "実際の係数の調整は学習基盤と対局評価（未実装、#262）で決める"
  ]
}
*/
struct DiversityRegularizerOptions {
    double coefficient = 0.0;
};

/*
{
  "責務": {
    "PairwiseDisagreement": "メンバー2名の予測の不一致率を保持する"
  },
  "フィールド": {
    "left": "比較する1人目のメンバー番号（入力の添字）",
    "right": "比較する2人目のメンバー番号（left より大きい）",
    "rate": "予測が一致しなかったサンプルの割合（0以上1以下）"
  }
}
*/
struct PairwiseDisagreement {
    std::size_t left = 0;
    std::size_t right = 0;
    double rate = 0.0;
};

/*
{
  "責務": {
    "DisagreementReport": "アンサンブル全体の予測の不一致を集計した結果を保持する"
  },
  "フィールド": {
    "member_count": "メンバー数（2以上）",
    "sample_count": "サンプル数（1以上）",
    "pairs": "メンバーの組ごとの不一致率。左の番号、次に右の番号の昇順",
    "mean_disagreement": "全組の不一致率の平均（0以上1以下）。多様性の報酬として使う"
  },
  "補足": [
    "組の数は member_count * (member_count - 1) / 2 件になる"
  ]
}
*/
struct DisagreementReport {
    std::size_t member_count = 0;
    std::size_t sample_count = 0;
    std::vector<PairwiseDisagreement> pairs;
    double mean_disagreement = 0.0;
};

/*
{
  "責務": {
    "RegularizedLoss": "多様性を入れた損失の内訳を保持する"
  },
  "フィールド": {
    "accuracy_loss": "精度の損失（0以上の有限値）",
    "mean_disagreement": "損失へ用いた平均不一致率（0以上1以下）",
    "coefficient": "用いた多様性報酬の係数",
    "loss": "accuracy_loss - coefficient * mean_disagreement"
  }
}
*/
struct RegularizedLoss {
    double accuracy_loss = 0.0;
    double mean_disagreement = 0.0;
    double coefficient = 0.0;
    double loss = 0.0;
};

/*
{
  "責務": {
    "measure_disagreement": "メンバーごとのサンプル予測ラベルから、組ごとの予測不一致率と平均を純粋関数として計算する"
  },
  "処理": [
    "メンバー数が2以上で、全メンバーのサンプル数が等しく1以上であることを検証する",
    "組ごとに予測ラベルが異なるサンプルの数を数え、サンプル数で割って不一致率にする",
    "全組の不一致率の平均を求める"
  ],
  "引数": {
    "predictions": "predictions[member][sample] の予測ラベル。例として探索で選んだ指し手の番号を入れる"
  },
  "戻り値": {
    "report": "組ごとの不一致率と平均を含む集計結果"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態も使わない"
  },
  "エラー": {
    "invalid_argument": "メンバーが2人未満、サンプルが0、メンバー間でサンプル数が異なる"
  },
  "補足": [
    "予測の一致判定は同じラベル値かどうかだけで行い、分布の差は扱わない"
  ]
}
*/
[[nodiscard]] DisagreementReport measure_disagreement(const std::vector<std::vector<std::uint32_t>>& predictions);

/*
{
  "責務": {
    "compute_diversity_regularized_loss": "精度の損失から多様性の報酬を引いた損失を純粋関数として計算する"
  },
  "処理": [
    "精度の損失が有限かつ0以上であることを検証する",
    "係数が有限かつ0以上1以下であることを検証する",
    "不一致率の平均が有限かつ0以上1以下であることを検証する",
    "loss = accuracy_loss - coefficient * mean_disagreement を計算する"
  ],
  "引数": {
    "accuracy_loss": "メンバーの予測と正解の差から得た精度の損失",
    "report": "measure_disagreement の結果",
    "options": "多様性報酬の係数"
  },
  "戻り値": {
    "loss": "内訳を含む正則化済みの損失"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態も使わない"
  },
  "エラー": {
    "invalid_argument": "精度の損失が負または有限でない、係数が範囲外、不一致率の平均が範囲外"
  },
  "補足": [
    "係数0のときは精度の損失をそのまま返す",
    "報酬の最大値は係数と不一致率の平均の積であり、係数が1以下・平均が1以下なので、報酬は1を超えない"
  ]
}
*/
[[nodiscard]] RegularizedLoss compute_diversity_regularized_loss(double accuracy_loss, const DisagreementReport& report,
                                                                 const DiversityRegularizerOptions& options = {});

} // namespace kadoka::ensemble

#endif // KADOKA_ENSEMBLE_DIVERSITY_REGULARIZER_HPP
