#pragma once

// メタルスライムのロムの評価 RomObjective を提供する（候補手の ROM 特徴量を Specialty の評価結果へ写す）。
// 依存: kadoka_shogi_specialty（SpecialtyObjective・ObjectiveResult）、kadoka_shogi_rom（RomFeatures）

#include "kadoka/rom/rom_features.hpp"
#include "kadoka/specialty/objective.hpp"

namespace kadoka::rom {

/*
{
  "責務": { "RomObjective": "候補手を接触回避・一方的利益の観点で評価する（stateless・評価は局面を読むだけ）" },
  "フィールド": { "weights_": "ROM スコア式の重み" },
  "処理": [
    "候補の before と move から ROM 特徴量を計算する",
    "rom_score で [-1,1] のスコアにする",
    "信頼度を 1 にする",
    "内訳を metrics に入れる"
  ],
  "副作用": {},
  "エラー": { "invalid_argument": "candidate.before が空、または結果が範囲外" },
  "補足": ["CandidateContext ごとに呼ばれるため、局面単位の文脈の共有は呼び出し側が build_turn_context で行う（Objective 側の共有は後続単位）"]
}
*/
class RomObjective final : public specialty::SpecialtyObjective {
  public:
    /*
    {
      "責務": { "RomObjective": "重みを受け取って評価器を作る" },
      "引数": { "weights": "ROM スコア式の重み（負や非有限は rom_score が拒否する）" },
      "戻り値": {},
      "副作用": {},
      "エラー": {}
    }
    */
    explicit RomObjective(RomWeights weights = RomWeights{});

    /*
    {
      "責務": { "evaluate": "候補1手を ROM の観点で評価する" },
      "引数": {
        "candidate": "候補の文脈（before と move を使う）",
        "episode": "対局状態（ROM は使わない）"
      },
      "戻り値": {
        "result": "score は ROM スコア、confidence は 1、metrics に ROM の内訳（接触・離脱・逃走の深さ・分岐・追撃・一方的利益・殴り合い・行き止まり・別地点の反撃・詰めろ・脅威の応じ方）"
      },
      "副作用": {},
      "エラー": { "invalid_argument": "candidate.before が空、または結果が範囲外" }
    }
    */
    [[nodiscard]] specialty::ObjectiveResult evaluate(const specialty::CandidateContext& candidate,
                                                      const specialty::EpisodeState& episode) const override;

  private:
    RomWeights weights_{};
};

} // namespace kadoka::rom
