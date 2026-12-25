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
  "責務": { "build_usi_history": "USI の position の初期局面と指し手列から、対局の局面履歴（初期局面から現局面まで）を作る（#217）" },
  "処理": [
    "初期局面を履歴の先頭に入れる",
    "各指し手を move_from_usi で合法手に変換し、適用した局面を履歴の末尾に追加する",
    "途中で合法でない手があれば全体を失敗とする"
  ],
  "引数": {
    "base": "position コマンドの初期局面（startpos または sfen で作ったもの）",
    "moves": "position コマンドの moves の後ろの指し手文字列の列"
  },
  "戻り値": { "history": "初期局面から現局面までの時系列の列。末尾が探索対象の局面に当たる。不正な手があれば nullopt" },
  "副作用": { "引数": "base と moves は変更しない" },
  "補足": [
    "返す列は SearchHistoryView の不変条件（先頭が初期局面、末尾が現局面）を満たす",
    "moves が空なら初期局面 1 つだけの列を返す"
  ]
}
*/
[[nodiscard]] std::optional<std::vector<Position>> build_usi_history(const Position& base,
                                                                     std::span<const std::string> moves);

} // namespace kadoka::shogi
