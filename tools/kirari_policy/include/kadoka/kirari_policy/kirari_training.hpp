#pragma once

#include "kadoka/kirari_policy/kirari_policy.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::shogi::kirari {

/*
{
  "責務": { "KirariTrainingExample": "教師 CE 学習で 1 局面分の入力と教師手を保持する" },
  "フィールド": {
    "position": "現局面。history の末尾と一致すること",
    "history": "局面履歴。初期局面から現局面までの局面列",
    "moves": "Core の合法手の列。空でないこと",
    "target": "教師手の moves 内の添字"
  },
  "補足": ["教師データの出どころ（自己生成か他者由来か）の記録は含めない（#469）"]
}
*/
struct KirariTrainingExample {
    Position position;
    std::vector<Position> history;
    std::vector<Move> moves;
    std::size_t target{0};
};

/*
{
  "責務": { "train_cross_entropy": "教師データの列で、交差エントロピー損失を指定の回数だけ学習する" },
  "処理": [
    "各エポックで例を先頭から順に 1 件ずつ train_ce_step へ渡して重みを更新する",
    "エポックごとに、その間の損失の平均を記録する",
    "順序は固定なので、同じ初期重みと同じ例なら結果は同じになる"
  ],
  "引数": {
    "network": "学習する方策。重みは更新される",
    "examples": "教師データの列。空でないこと",
    "epochs": "反復回数。1 以上",
    "learning_rate": "正の有限値"
  },
  "戻り値": { "epoch_loss": "エポックごとの平均損失の列（長さは epochs）" },
  "副作用": { "network": "重みが更新される" },
  "エラー": { "std::invalid_argument": "例が空、epochs が 0、学習率が不正、個々の例が不正" },
  "補足": [
    "学習データの読込や長時間の反復は含めない。本体の実行は #469 で扱う",
    "学習は対局の外で行い、推論中の重みは変えない（KIRARI_POLICY_V1 の方針）"
  ]
}
*/
std::vector<double> train_cross_entropy(KirariPolicyNetwork& network,
                                        const std::vector<KirariTrainingExample>& examples, std::uint32_t epochs,
                                        double learning_rate);

} // namespace kadoka::shogi::kirari
