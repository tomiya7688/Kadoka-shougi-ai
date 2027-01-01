#pragma once

#include "kadoka/blame/blame_assignment.hpp"
#include "kadoka/training/bad_move_label.hpp"

namespace kadoka::blame {

/*
{
  "責務": { "to_collapse_event": "悪手ラベルを blame 入力の崩壊イベントへ変換する" },
  "処理": [
    "ラベルの手数を崩壊の手数（size_t）へ写す",
    "深刻度は BadMoveLabel.severity をそのまま使う",
    "game_id と reasons は変換に使わない"
  ],
  "引数": { "label": "変換する悪手ラベル（game_id ごとに呼び出し側で振り分ける）" },
  "戻り値": { "CollapseEvent": "手数と深刻度を持つ崩壊イベント" },
  "副作用": [],
  "エラー": {
    "std::invalid_argument": "手数が std::size_t に収まらない場合。深刻度の範囲検査は assign_blame が行う"
  },
  "補足": [
    "信頼度（confidence）は深刻度に使わない",
    "変換の入力は game_id 単位の一覧とすること"
  ]
}
*/
CollapseEvent to_collapse_event(const shogi::training::BadMoveLabel& label);

} /* namespace kadoka::blame */
