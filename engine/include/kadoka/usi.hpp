#pragma once

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi {

/*
{
  "責務": { "move_to_usi": "Moveを USI の指し手文字列へ変換する" },
  "処理": ["打ちか通常手かを判定する", "取り駒の筋と段を USI の表記へ変換する", "成りなら末尾に + を付ける"],
  "引数": { "move": "変換する指し手" },
  "戻り値": { "text": "通常手は 7g7f、成りは 2c2b+、打ちは P*5e の形式。表せない指し手は空文字列" }
}
*/
[[nodiscard]] std::string move_to_usi(const Move& move);

/*
{
  "責務": { "move_from_usi": "USI の指し手文字列を、その局面の合法手の中から探す" },
  "処理": ["合法手を生成する", "各合法手を move_to_usi で文字列にする", "完全一致する最初の合法手を返す"],
  "引数": {
    "position": "指し手を解釈する局面",
    "text": "USI の指し手文字列"
  },
  "戻り値": { "move": "一致した合法手。合法手に無い・形式が不正なら nullopt" },
  "補足": ["形式の検査は文字列の完全一致で兼ねるため、move_to_usi が返す形式以外は受け付けない"]
}
*/
[[nodiscard]] std::optional<Move> move_from_usi(const Position& position, std::string_view text);

/*
{
  "責務": { "history_from_usi_moves": "開始局面に USI の指し手列を順に適用し、対局の局面履歴（canonical history）を作る（#217）" },
  "処理": [
    "開始局面を履歴の先頭に入れる",
    "各指し手を move_from_usi で現在局面の合法手から探す",
    "見つかった手で after_move して次の局面を履歴の末尾に追加する"
  ],
  "引数": {
    "initial": "指し手列を適用する開始局面（startpos または SFEN から作った局面）",
    "moves": "USI の指し手文字列の列（position コマンドの moves 以降）"
  },
  "戻り値": { "history": "開始局面から最後の指し手を適用した局面までの時系列。要素数は moves の数 + 1" },
  "副作用": { "履歴": "initial と moves は変更しない" },
  "エラー": {
    "std::invalid_argument": "合法手に無い、または形式が不正な指し手があった場合（どの位置の指し手かを例外文に含める）"
  },
  "補足": [
    "末尾の要素は、moves を全て適用した局面と一致する",
    "SearchRequest へ渡す履歴の不変条件（末尾が current position）を満たす"
  ]
}
*/
[[nodiscard]] std::vector<Position> history_from_usi_moves(const Position& initial,
                                                           std::span<const std::string_view> moves);

} // namespace kadoka::shogi
