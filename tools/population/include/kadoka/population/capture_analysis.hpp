#pragma once

// {
//   責務: [着手ごとの捕獲・再捕獲・個体数の増減と、捕獲の候補数を合法手から求める],
//   依存: [kadoka_shogi_core（合法手の生成・局面遷移・攻撃判定）]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <optional>

namespace kadoka::population {

/* {
  "責務": "CaptureAnalysis: 1手の捕獲と取り返しの情報を保持する",
  "フィールド": {
    "is_capture": "着手が相手の駒を取るか",
    "captured_type": "取った駒の種類（捕獲しない場合は空）",
    "own_population_delta": "着手直後の手番側の個体数の増減（捕獲で +1、打ち・移動で 0）",
    "enemy_population_delta": "着手直後の相手側の個体数の増減（捕獲で -1、それ以外で 0）",
    "recapturable": "相手が次の手で、動かした駒のある升を取り返せるか",
    "opponent_capture_options": "着手後に相手が取れる合法手の数（手番側の駒への脅威の数）",
    "own_capture_frontier": "着手前に手番側が取れる合法手の数（捕獲の候補の数）"
  },
  "処理": ["1: 着手前後の個体数の増減を求める", "2: 取り返しと脅威を合法手から数える"],
  "補足": "再捕獲の連鎖の深さは探索（Population Search）が読む。この構造体は1手分の観測だけを持つ"
} */
struct CaptureAnalysis {
    bool is_capture{false};
    std::optional<shogi::PieceType> captured_type{};
    int own_population_delta{0};
    int enemy_population_delta{0};
    bool recapturable{false};
    int opponent_capture_options{0};
    int own_capture_frontier{0};
};

/* {
  "責務": "count_capture_moves: 手番側が取れる合法手の数を数える",
  "処理": ["1: 合法手を生成する", "2: 行き先の升に相手の駒がある手を数える"],
  "引数": {"position": "数える局面（変更しない）"},
  "戻り値": "捕獲の合法手の数",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] int count_capture_moves(const shogi::Position& position);

/* {
  "責務": "analyze_move: 合法手1手について捕獲・取り返し・個体数の増減を求める",
  "処理": ["1: 着手が合法手に含まれるか確かめる", "2: 取る駒と着手前後の個体数を求める", "3: 着手後の相手の応手から取り返しと脅威を数える"],
  "引数": {"position": "着手前の局面（変更しない）", "move": "分析する合法手"},
  "戻り値": "捕獲と取り返しの分析結果",
  "副作用": "なし",
  "エラー": "着手が合法手でない場合は std::invalid_argument"
} */
[[nodiscard]] CaptureAnalysis analyze_move(const shogi::Position& position, const shogi::Move& move);

} // namespace kadoka::population
