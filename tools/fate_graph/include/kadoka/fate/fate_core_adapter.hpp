#pragma once

/*
{
  "責務": {
    "fate_core_adapter": "Core の盤面・合法手・王手判定から、運命の案内人の未来事象の検出と候補手の DestroyCost を作る接続層"
  },
  "依存": ["kadoka_shogi_core（盤面・合法手・王手判定）", "kadoka_shogi_fate_graph（型と純粋関数）"],
  "補足": [
    "探索（PV・上位応手）と反事実の確認は含まない。前提の抽出と必要性の確認は後続単位（#387）",
    "未来事象は v0 の8種（詰み・玉周辺への侵入・大きな駒得・成り・筋の開通・突破・要所の占有・玉の逃げ道の除去）を検出する。後の4種の既定の定義は detect_future_events の補足を見る（#387）"
  ]
}
*/

#include "kadoka/fate/fate_graph.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <vector>

namespace kadoka::fate {

/*
{
  "責務": { "DetectedFutureEvent": "相手の1手から検出した未来事象1件を表す" },
  "フィールド": {
    "type": "未来事象の種類",
    "opponent_move": "事象を起こした相手の手",
    "captured_value": "大きな駒得の場合に取られる自分の駒の価値（歩=1の目盛り）。他の事象では 0"
  }
}
*/
struct DetectedFutureEvent {
    FutureEventType type{FutureEventType::MateAttack};
    shogi::Move opponent_move{};
    int captured_value{0};
};

/*
{
  "責務": { "detect_future_events": "相手の手番の局面で、相手の合法手から未来事象（詰み・玉周辺への侵入・大きな駒得・成り・筋の開通・突破・要所の占有・玉の逃げ道の除去）を検出する" },
  "処理": [
    "1: 自玉の位置を探す。盤上に無ければ例外",
    "2: 手の前の筋の開通と玉の逃げ道の数を1回だけ求める",
    "3: 相手の合法手を生成し、1手ずつ次の局面を作る",
    "4: 成る手は Promotion とする",
    "5: 取る手で取られる駒の価値が大きな駒得の下限（5）以上なら MajorMaterialGain とする",
    "6: 次の局面で自玉に王手がかかる場合、自分に合法手が無ければ MateAttack、有れば KingZoneInvasion とする",
    "7: 王手でなくても、移動先が自玉の周囲8マスなら KingZoneInvasion とする",
    "8: 手の前に届かず手の後に玉へ届く相手の長い駒の線があれば LineOpening（筋の開通）とする",
    "9: 自陣（手前3段）へ入り、入った先が自分の利きに無ければ Breakthrough（突破）とする（元が自陣の駒の動きは除く）",
    "10: 中央（5五周辺の3×3）へ入り、入った先が自分の利きに無ければ ImportantSquareOccupation（要所の占有）とする（元が中央の駒の動きは除く）",
    "11: 手の前に玉の逃げ道があり、王手にならず、手の後に0になれば EscapeSquareRemoval（玉の逃げ道の除去）とする"
  ],
  "引数": { "position": "相手が手番で、自分が1手指した後の局面" },
  "戻り値": { "events": "検出した事象の一覧（相手の合法手の生成順。1手から複数の事象が出ることがある）" },
  "エラー": { "std::invalid_argument": "自玉が盤上に無い" },
  "副作用": "なし",
  "補足": [
    "王手を玉の危険（KingZoneInvasion）として扱う。詰みは MateAttack として別に数える",
    "大きな駒得の下限 5（銀相当）は仮の値（#387）。対局での測定で定める"
  ]
}
*/
[[nodiscard]] std::vector<DetectedFutureEvent> detect_future_events(const shogi::Position& position);

/*
{
  "責務": { "destroy_cost_of_move": "候補手の後に相手が取りうる自分の駒の価値の合計（DestroyCost）を求める" },
  "処理": [
    "1: 候補手が合法手であることを確かめる",
    "2: 候補手の後の局面で、相手の合法手のうち取る手を集める",
    "3: 取られるマスを重複なく集め、そのマスの自分の駒の価値を合計する（歩=1の目盛り）"
  ],
  "引数": {
    "before": "候補手を指す前の局面（自分が手番）",
    "my_move": "自分の候補手（before の合法手であること）"
  },
  "戻り値": { "cost": "取られうる駒の価値の合計（0以上）" },
  "エラー": { "std::invalid_argument": "候補手が before の合法手でない" },
  "副作用": "なし",
  "補足": [
    "動かした駒が取られる場合（捨て駒）もこの合計に含む",
    "取り合いの損得（SEE）は応手の列挙が要るため含まない（後続単位）"
  ]
}
*/
[[nodiscard]] double destroy_cost_of_move(const shogi::Position& before, const shogi::Move& my_move);

} // namespace kadoka::fate
