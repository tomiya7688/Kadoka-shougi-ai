#include "kadoka/human_policy/human_game.hpp"

namespace kadoka::human_policy {

/* {
  "責務": { "is_human_vs_human": "1局の棋譜が人間同士の対局として Human Policy の教師に使えるかを判定する" },
  "処理": [
    "由来が human_vs_human であることを確かめる",
    "取得元で人間同士と確認できている（human_verified）ことを確かめる",
    "指し手が1手以上あることを確かめる"
  ],
  "引数": { "game": "判定する棋譜" },
  "戻り値": { "usable": "教師に使えるならtrue" },
  "副作用": [ "なし" ],
  "エラー": { "なし": "不完全な棋譜は例外にせず false とする" }
} */
bool is_human_vs_human(const HumanGame& game) {
    return game.origin == GameOrigin::human_vs_human && game.human_verified && !game.moves.empty();
}

} // namespace kadoka::human_policy
