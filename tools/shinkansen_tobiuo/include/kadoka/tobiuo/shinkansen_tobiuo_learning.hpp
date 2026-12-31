#pragma once

// {
//   責務: [新幹線トビウオの Self Complexity Predictor の学習: 教師標本の作成と線形の重みの当てはめ（Issue #327）],
//   依存: [kadoka_shogi_shinkansen_tobiuo] [kadoka_shogi_alpha_beta]
// }

#include "kadoka/tobiuo/shinkansen_tobiuo.hpp"

#include <vector>

namespace kadoka::tobiuo {

/*
{
  "責務": { "TeacherSample": "候補手の特徴量と、実際に測った将来の自分の計算費用の組" },
  "フィールド": {
    "features": "候補手の特徴量",
    "future_compute": "教師の探索で測った次の自分の手番の費用"
  }
}
*/
struct TeacherSample {
    SelfComplexityFeatures features{};
    double future_compute = 0.0;
};

/*
{
  "責務": { "make_teacher_sample": "候補手を指した後の自分の手番を実際に探索し、教師標本を作る（counterfactual relabel）" },
  "処理": [
    "候補手の特徴量を 3 手先の読みで求める",
    "相手の全応手の後を αβ 探索し、探索ノード数の平均を費用とする"
  ],
  "引数": {
    "position": "手番側が指す局面",
    "move": "候補手（合法手であること）",
    "config": "候補幅の許容幅を持つ設定",
    "teacher_depth": "教師の探索の深さ（1 以上）"
  },
  "戻り値": { "sample": "特徴量と費用。相手の応手が無ければ費用 0" },
  "副作用": {},
  "エラー": { "std::invalid_argument": "teacher_depth が 1 未満" }
}
*/
[[nodiscard]] TeacherSample make_teacher_sample(const shogi::Position& position, const shogi::Move& move,
                                                const TobiuoConfig& config, int teacher_depth);

/*
{
  "責務": { "fit_self_complexity_weights": "教師標本に公式の予測式の重みを最小二乗（微小な ridge）で当てはめる" },
  "処理": ["正規方程式を作り、部分ピボット付きの消去法で解く"],
  "引数": {
    "samples": "教師標本（4 件以上）",
    "base": "重み以外を引き継ぐ設定"
  },
  "戻り値": { "config": "重みと定数項を置き換えた設定" },
  "副作用": {},
  "エラー": { "std::invalid_argument": "標本が 4 件未満、または future_discount が 0" }
}
*/
[[nodiscard]] TobiuoConfig fit_self_complexity_weights(const std::vector<TeacherSample>& samples,
                                                       const TobiuoConfig& base);

// {
//   責務: [mean_prediction_error: 公式の予測式の平均絶対誤差（future compute prediction error）を返す],
//   引数: [samples: 教師標本] [config: 重み],
//   戻り値: [error: 平均絶対誤差。標本が無ければ 0],
//   処理: [1: 予測と費用の差の絶対値を平均する]
// }
[[nodiscard]] double mean_prediction_error(const std::vector<TeacherSample>& samples, const TobiuoConfig& config);

} // namespace kadoka::tobiuo
