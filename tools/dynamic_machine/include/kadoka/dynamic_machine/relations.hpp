#pragma once

/*
{
  "責務": { "relations": "1局面の駒の関係（接触グラフ・構造・脅威・玉の守り）を、差分を取れる要素の集合として抽出する（#359）" },
  "補足": ["依存: kadoka_shogi_core（局面・合法手・攻撃判定）"]
}
*/

#include "kadoka/position.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace kadoka::dynamic_machine {

/*
{
  "責務": { "RelationKind": "関係の要素の種類を表す" },
  "フィールド": {
    "Attack": "敵駒への利き",
    "Defend": "味方駒への利き",
    "Pin": "走り駒の先の敵駒が、より価値の高い敵駒を隠している",
    "Skewer": "走り駒の先の敵駒が、より価値の低い敵駒を隠している",
    "Discovered": "味方駒がどけば走り駒の利きが敵駒に届く",
    "Exchange": "利きと受けの両方がある駒の升",
    "KingContact": "敵玉かその周囲8升への利き",
    "Pawn": "歩の位置（歩形）",
    "Castle": "玉の周囲8升の味方駒（囲い）",
    "Shelter": "玉の前方3筋（3段まで）の味方の歩",
    "OpenFile": "自分の歩が無い筋",
    "OpenDiagonal": "自分の歩が無い長さ5以上の斜めの筋",
    "Blockade": "歩の直前を敵駒がふさいでいる",
    "Check": "王手になる合法手",
    "Mate": "詰みになる合法手",
    "CaptureThreat": "敵の利きに入る非玉駒",
    "PromotionThreat": "成れる擬似合法手",
    "Target": "敵の利きがあり、受けが無いか、より安い駒に狙われている駒"
  }
}
*/
enum class RelationKind : std::uint8_t {
    Attack = 1,
    Defend,
    Pin,
    Skewer,
    Discovered,
    Exchange,
    KingContact,
    Pawn,
    Castle,
    Shelter,
    OpenFile,
    OpenDiagonal,
    Blockade,
    Check,
    Mate,
    CaptureThreat,
    PromotionThreat,
    Target,
};

// 関係の要素。上位から 種類・色・3つの値を詰めた整数。
using RelationElement = std::uint32_t;

/*
{
  "責務": { "relation_kind": "要素から関係の種類を取り出す" },
  "引数": { "element": "関係の要素" },
  "戻り値": { "kind": "種類" }
}
*/
[[nodiscard]] constexpr RelationKind relation_kind(RelationElement element) noexcept {
    return static_cast<RelationKind>(element >> 24U);
}

/*
{
  "責務": { "BoardRelations": "両色の関係の要素を分類して保持する（各列は昇順で重複なし）" },
  "フィールド": {
    "contact": "接触グラフの辺",
    "structure": "構造の要素",
    "threat": "脅威の要素",
    "king_defenders": "色ごとの玉の周囲8升にいる味方駒数",
    "king_escapes": "色ごとの玉が逃げられる升数（味方駒が無く敵の利きも無い周囲の升）"
  }
}
*/
struct BoardRelations {
    std::vector<RelationElement> contact{};
    std::vector<RelationElement> structure{};
    std::vector<RelationElement> threat{};
    std::array<int, 2> king_defenders{};
    std::array<int, 2> king_escapes{};
};

/*
{
  "責務": { "reachable_squares": "駒の利きが届く升（味方駒の升を含む）を返す" },
  "処理": ["駒の動きの方向ごとに進み、走り駒は最初の駒の升で止める"],
  "引数": {
    "position": "局面",
    "from": "駒のある升"
  },
  "戻り値": { "squares": "利きが届く升の列（空升なら空）" }
}
*/
[[nodiscard]] std::vector<shogi::Square> reachable_squares(const shogi::Position& position, shogi::Square from);

/*
{
  "責務": { "add_relations": "1色分の関係の要素を追加する" },
  "処理": ["接触・構造・脅威・玉の守りの順に要素を足す"],
  "引数": {
    "side_position": "color を手番にした局面",
    "color": "対象の色",
    "relations": "追加先（呼び出し後に normalize_relations が必要）"
  },
  "戻り値": []
}
*/
void add_relations(const shogi::Position& side_position, shogi::Color color, BoardRelations& relations);

/*
{
  "責務": { "normalize_relations": "各列を昇順にして重複を除く" },
  "引数": { "relations": "整える関係" },
  "戻り値": []
}
*/
void normalize_relations(BoardRelations& relations);

/*
{
  "責務": { "relation_distance": "2つの要素の列の対称差の大きさを返す（増えた数と減った数の合計）" },
  "引数": {
    "before": "着手前の要素（昇順・重複なし）",
    "after": "着手後の要素（昇順・重複なし）"
  },
  "戻り値": { "distance": "片方にだけある要素の数" }
}
*/
[[nodiscard]] double relation_distance(const std::vector<RelationElement>& before,
                                       const std::vector<RelationElement>& after);

} // namespace kadoka::dynamic_machine
