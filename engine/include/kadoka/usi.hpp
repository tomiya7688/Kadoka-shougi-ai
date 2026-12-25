#pragma once

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <optional>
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
  "責務": { "usi_history_from_moves": "開始局面と USI の指し手列から、受理された局面の時系列（千日手の履歴）を作る（#217）" },
  "処理": [
    "開始局面を履歴の先頭に入れる",
    "各 USI 指し手を、直前の履歴末尾の局面で move_from_usi により合法手へ解釈する",
    "解釈した指し手で after_move を作り、履歴の末尾へ追加する",
    "解釈できない指し手が一つでもあれば、途中の結果を捨てて nullopt を返す"
  ],
  "引数": {
    "start": "履歴の先頭の局面（startpos または SFEN から作った局面）",
    "moves": "時系列順の USI 指し手文字列の列"
  },
  "戻り値": { "history": "開始局面から最後の指し手の後までの局面列。要素数は moves の数 + 1 で、末尾は全指し手を適用した局面" },
  "補足": [
    "返した履歴は SearchHistoryView と adjudicate_repetition へそのまま渡せる",
    "千日手の判定は行わない。局面列を作るだけ（#217）"
  ]
}
*/
[[nodiscard]] std::optional<std::vector<Position>> usi_history_from_moves(const Position& start,
                                                                          const std::vector<std::string>& moves);

} // namespace kadoka::shogi
