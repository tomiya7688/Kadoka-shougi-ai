#include "kadoka/blame/collapse_from_bad_move.hpp"

#include <cstddef>
#include <limits>
#include <stdexcept>

namespace kadoka::blame {

/*
{
  "責務": { "to_collapse_event": "悪手ラベルを blame 入力の崩壊イベントへ変換する" },
  "処理": [
    "手数が size_t に収まるか確認する",
    "手数と深刻度を CollapseEvent に写す"
  ],
  "引数": { "label": "変換する悪手ラベル" },
  "戻り値": { "CollapseEvent": "手数と深刻度を持つ崩壊イベント" },
  "エラー": {
    "std::invalid_argument": "手数が size_t の範囲を超える場合"
  }
}
*/
CollapseEvent to_collapse_event(const shogi::training::BadMoveLabel& label) {
    /* 32bit 環境では size_t が手数の範囲より狭いため、写せない手数は拒否する。 */
    if (label.ply > std::numeric_limits<std::size_t>::max())
        throw std::invalid_argument("label ply does not fit in std::size_t");

    CollapseEvent event;
    event.ply = static_cast<std::size_t>(label.ply);
    /* 深刻度は変換せずそのまま渡す。範囲の検査は assign_blame に任せる。 */
    event.severity = label.severity;
    return event;
}

} /* namespace kadoka::blame */
