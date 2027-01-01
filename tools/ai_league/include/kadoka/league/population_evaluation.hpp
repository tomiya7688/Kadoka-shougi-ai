#pragma once

/* {
  "責務": "[Nash averaging による Population 評価: RatingStore の対局履歴から個体ratingと対戦ベクトルとNash重みと集団寄与を別々の項目として算出する（Issue #239）]",
  "依存": "[kadoka_shogi_rating_store（RatingStore の対局履歴と Glicko rating）]"
} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/league/rating_store.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::league {

/* {
  "責務": "[PopulationEvaluation: 個体ごとの4種類の評価値を別々の配列で保持する。添字は participants の順（ParticipantId の安定順）に揃う]",
  "フィールド": {
    "participants": "評価対象の個体ID（安定順）",
    "individual_ratings": "Glicko-1 の個体 rating（RatingStore の値をそのまま使う）",
    "individual_uncertainties": "個体 rating の不確実性（RD）",
    "matchup_vectors": "i 行 j 列の得点率（先手後手を合算した平均得点、勝ち1・引分け0.5・負け0）。対局が無い組は 0.5 だが matchup_games が 0 で区別できる",
    "matchup_games": "i 行 j 列の対局数（matchup_vectors の母数）",
    "nash_weights": "全個体の対局結果から求めた対称ゼロ和ゲームのNash均衡の重み（非負、合計1）",
    "population_contributions": "i を除いた集団のNash混合に対して i が勝つ度合い（0以上）。0 は集団に必要ない個体"
  },
  "補足": [
    "4種類の値は互いに変換せず別の項目として保持する",
    "individual_ratings は Elo 系の順位であり、nash_weights と population_contributions はゲームの循環相性を反映する",
    "Nash均衡の重みは一意とは限らない。全個体が同じ結果の場合、任意の混合が均衡になるため、solver の決定的な選び方に従う"
  ]
} */
struct PopulationEvaluation {
    std::vector<best::ParticipantId> participants;
    std::vector<double> individual_ratings;
    std::vector<double> individual_uncertainties;
    std::vector<std::vector<double>> matchup_vectors;
    std::vector<std::vector<std::uint64_t>> matchup_games;
    std::vector<double> nash_weights;
    std::vector<double> population_contributions;
};

/* {
  "責務": "[evaluate_population: RatingStore の全対局履歴から PopulationEvaluation を算出する]",
  "処理": [
    "participants の安定順に添字を割り当てる",
    "history の各対局を先手・後手の両方向から対戦ベクトルに集計する",
    "対局数のある組から対称ゲームの利得行列（得点率から0.5を引いた値）を作る",
    "全個体の Nash 均衡重みを求める",
    "各個体を除いた集団の Nash 混合に対する勝ち度合いを集団寄与として求める"
  ],
  "引数": { "store": "対局履歴と個体ratingを持つ RatingStore" },
  "戻り値": { "evaluation": "個体ごとの4種類の評価値" },
  "エラー": { "std::runtime_error": "Nash 均衡の LP が数値的に解けない（有限でない値や反復上限）" },
  "補足": [
    "対局が無い組は利得0（均衡計算では中立）として扱い、matchup_games で未対局を区別できる",
    "集団寄与は個体ごとに Nash 計算を1回行うため、全体で個体数 n に対して n+1 回の LP を解く"
  ]
} */
[[nodiscard]] PopulationEvaluation evaluate_population(const RatingStore& store);

/* {
  "責務": "[find_rating_hidden_members: Elo（Glicko rating）の中央値より低いのに集団寄与が正の個体を返す。Eloだけなら捨てられるが集団には必要な個体を検出する]",
  "引数": { "evaluation": "evaluate_population の結果" },
  "戻り値": { "members": "条件を満たす個体ID（participants の安定順）" },
  "補足": [
    "中央値は個体数が偶数の時は中央2値の平均。rating が中央値より厳密に低い個体だけを対象にする",
    "集団寄与は 1e-9 を超えた場合に正とみなす"
  ]
} */
[[nodiscard]] std::vector<best::ParticipantId> find_rating_hidden_members(const PopulationEvaluation& evaluation);

} /* namespace kadoka::league */
