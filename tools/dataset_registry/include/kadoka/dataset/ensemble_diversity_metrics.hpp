#ifndef KADOKA_DATASET_ENSEMBLE_DIVERSITY_METRICS_HPP
#define KADOKA_DATASET_ENSEMBLE_DIVERSITY_METRICS_HPP

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::dataset {

/*
{
  "責務": {
    "EnsembleMemberOutcome": "同じ評価サンプル群に対する1メンバーの正誤を保持する"
  },
  "フィールド": {
    "member_id": "メンバーの識別子。空は不可、入力内で重複不可",
    "correct": "サンプルごとの正誤。true は正解、false は誤り。全メンバーで同じ長さでなければならない"
  },
  "補足": [
    "正誤は局面の最善手一致や対局の勝敗など、呼び出し側が定義した2値の結果を想定する",
    "誤差の相関は誤り（false）の指示関数どうしの相関として求める"
  ]
}
*/
struct EnsembleMemberOutcome {
    std::string member_id;
    std::vector<bool> correct;
};

/*
{
  "責務": {
    "EnsembleMemberDiversity": "メンバー1人分の正答率と一意正解の寄与を保持する"
  },
  "フィールド": {
    "member_id": "メンバーの識別子（入力と同じ）",
    "accuracy": "正答率（正解数 / サンプル数）",
    "unique_win_count": "このメンバーだけが正解したサンプル数",
    "unique_win_share": "一意正解の割合（unique_win_count / サンプル数）"
  },
  "補足": [
    "一意正解は、他の全メンバーが誤ったサンプルでこのメンバーだけが正解した場合を数える"
  ]
}
*/
struct EnsembleMemberDiversity {
    std::string member_id;
    double accuracy = 0.0;
    std::uint64_t unique_win_count = 0;
    double unique_win_share = 0.0;
};

/*
{
  "責務": {
    "PairwiseErrorCorrelation": "2メンバーの誤りの相関を保持する"
  },
  "フィールド": {
    "first_id": "入力順で先のメンバーID",
    "second_id": "入力順で後のメンバーID",
    "correlation": "誤りの指示関数どうしのPearson相関（phi係数）。片方の誤りが全サンプルで同じ（全て誤り、または全て正解）なら定義できないため empty"
  }
}
*/
struct PairwiseErrorCorrelation {
    std::string first_id;
    std::string second_id;
    std::optional<double> correlation;
};

/*
{
  "責務": {
    "EnsembleDiversityMetrics": "アンサンブルの強さと多様性の指標一式を保持する"
  },
  "フィールド": {
    "sample_count": "評価したサンプル数（1以上）",
    "member_count": "メンバー数（2以上）",
    "majority_vote_accuracy": "多数決アンサンブルの正答率。正解票が過半数のサンプルを正解とする",
    "mean_member_accuracy": "メンバー正答率の単純平均",
    "members": "メンバーごとの指標。入力順",
    "pairs": "全メンバー組の誤り相関。入力順で i < j の組",
    "mean_error_correlation": "定義できた組の誤り相関の平均。定義できた組が無い場合は empty"
  },
  "補足": [
    "同数票（偶数メンバーで正解票と誤り票が同数）は正解と扱わない",
    "majority_vote_accuracy - mean_member_accuracy が多数決による強さの上積みを表す"
  ]
}
*/
struct EnsembleDiversityMetrics {
    std::uint64_t sample_count = 0;
    std::uint32_t member_count = 0;
    double majority_vote_accuracy = 0.0;
    double mean_member_accuracy = 0.0;
    std::vector<EnsembleMemberDiversity> members;
    std::vector<PairwiseErrorCorrelation> pairs;
    std::optional<double> mean_error_correlation;
};

/*
{
  "責務": {
    "compute_ensemble_diversity_metrics": "メンバーの正誤から、強さ・誤り相関・一意正解の寄与を計算する純粋関数"
  },
  "引数": {
    "members": "同じサンプル群に対する各メンバーの正誤。2件以上必要"
  },
  "戻り値": {
    "metrics": "アンサンブルの強さと多様性の指標"
  },
  "エラー": {
    "invalid_argument": "メンバーが2件未満、サンプルが0件、メンバー間でサンプル数が一致しない、IDが空または重複する場合"
  },
  "補足": [
    "乱数や外部状態に依存せず、同じ入力には常に同じ結果を返す"
  ]
}
*/
EnsembleDiversityMetrics compute_ensemble_diversity_metrics(std::span<const EnsembleMemberOutcome> members);

} /* namespace kadoka::dataset */

#endif /* KADOKA_DATASET_ENSEMBLE_DIVERSITY_METRICS_HPP */
