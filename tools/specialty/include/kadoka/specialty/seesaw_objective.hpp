#pragma once

/*
{
  "責務": [
    "シーソーの合成対称性Objective（SeesawObjective）を提供する。参照実装 PieceSymmetryObjective は変更しない"
  ],
  "依存": [
    "kadoka_shogi_specialty（SpecialtyObjective）",
    "seesaw_symmetry（成分の測定）"
  ]
}
*/

#include "kadoka/specialty/objective.hpp"
#include "kadoka/specialty/seesaw_symmetry.hpp"

#include <string_view>

namespace kadoka::specialty::seesaw {

// 評価関数の識別子と版（config と telemetry で使う）
inline constexpr std::string_view kSeesawObjectiveId = "lr_seesaw_composite";
inline constexpr int kSeesawObjectiveVersion = 1;

/*
{
  "責務": {
    "SeesawObjective": "手後の局面の合成対称度（成分の重み付き平均）を評価する（stateless・1-ply）"
  },
  "処理": [
    "1: 手後の局面の成分ごとの対称度を測る",
    "2: 合成値を 2*total-1 で [-1,1] に写す",
    "3: 手前が分かれば RepairGain を内訳に足す"
  ],
  "フィールド": {
    "weights": "成分の重み（構築時に検査する）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "重みが不正なら構築時に invalid_argument"
  ]
}
*/
class SeesawObjective final : public SpecialtyObjective {
  public:
    /*
    {
      "責務": {
        "SeesawObjective": "重みを検査して評価器を作る"
      },
      "引数": {
        "weights": "成分の重み"
      },
      "戻り値": [
        "なし"
      ],
      "副作用": [
        "なし"
      ],
      "エラー": [
        "重みが不正なら invalid_argument"
      ]
    }
    */
    explicit SeesawObjective(SymmetryWeights weights = {});

    /*
    {
      "責務": {
        "evaluate": "候補の手先の局面の合成対称度を評価する"
      },
      "処理": [
        "1: candidate.after の成分を測る",
        "2: score を 2*total-1 にする",
        "3: metrics に成分・残存非対称度・（手前があれば）RepairGain を入れる"
      ],
      "引数": {
        "candidate": "候補の文脈（after を使い、before があれば RepairGain を求める）",
        "episode": "対局状態（使わない）"
      },
      "戻り値": [
        "result: score は [-1,1]、confidence は 1.0、metrics は成分ごとの値"
      ],
      "副作用": [
        "なし"
      ],
      "エラー": [
        "結果が範囲外なら invalid_argument"
      ]
    }
    */
    [[nodiscard]] ObjectiveResult evaluate(const CandidateContext& candidate,
                                           const EpisodeState& episode) const override;

  private:
    // 成分の重み（構築時に検査済み）
    SymmetryWeights weights_;
};

} // namespace kadoka::specialty::seesaw
