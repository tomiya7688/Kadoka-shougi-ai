#pragma once

#include "kadoka/obake_maru/maru_config.hpp"
#include "kadoka/obake_maru/maru_random.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <vector>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "MaruCandidate": "まるが自分の知識から作った候補手 1 件を表す。合法かどうかは持たない" },
  "フィールド": {
    "move": "候補の指し手。違法な指し手を含み得る",
    "moved_type": "動かす駒の種類（成る前の種類）。打ちでは打つ駒の種類",
    "is_drop": "打ちなら真"
  },
  "補足": ["合法性の判定は Core / Runtime が行い、ここでは扱わない"]
}
*/
struct MaruCandidate {
    Move move{};
    PieceType moved_type{PieceType::None};
    bool is_drop{false};
};

/*
{
  "責務": { "MaruCandidateGenerator": "観測した局面から、まる自身の不完全な移動知識で候補手を作る" },
  "処理": [
    "盤上の自駒を走査し、知っている動きで移動先を列挙する",
    "成れる駒は、成りと不成の両方を候補にする",
    "持ち駒を、空いている全マスへ打つ候補にする（設定で制限を知らない場合）",
    "候補の順序を seed 由来の乱数で混ぜる"
  ],
  "補足": [
    "Core の完全な合法手生成器（generate_legal_moves）は呼ばない",
    "移動の知識が不完全なので、違法手を意図的に含む"
  ]
}
*/
class MaruCandidateGenerator {
  public:
    /*
    {
      "責務": { "generate": "局面から候補手の列を作り、seed 由来の順序で返す" },
      "処理": [
        "手番側の駒を盤の走査順に調べる",
        "駒の種類ごとの歩数の知識で移動先を作る",
        "滑る駒は、設定に応じて途中の駒を無視して先まで進む",
        "持ち駒を打つ候補を作る",
        "候補列を Fisher-Yates で混ぜる"
      ],
      "引数": {
        "position": "観測した局面",
        "config": "移動知識の範囲を決める設定",
        "rng": "候補順序に使う乱数。引く回数は候補数で決まる"
      },
      "戻り値": { "candidates": "混ぜた後の候補列" },
      "副作用": { "rng": "候補数に応じて乱数を引く" }
    }
    */
    [[nodiscard]] std::vector<MaruCandidate> generate(const Position& position, const MaruConfig& config,
                                                      MaruRandom& rng) const;
};

} // namespace kadoka::shogi::obake_maru
