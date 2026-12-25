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
  "責務": { "replay_usi_history": "開始局面と USI の指し手列から、対局の canonical history（局面列）を作る" },
  "処理": [
    "開始局面を先頭に入れる",
    "各指し手を move_from_usi で合法手に変換し、適用した局面を末尾に追加する",
    "途中で合法でない手があれば例外を投げる"
  ],
  "引数": {
    "initial": "開始局面（startpos または sfen で指定された局面）",
    "moves": "USI の指し手文字列の列（position コマンドの moves の後ろ）"
  },
  "戻り値": { "history": "開始局面から現在局面までの時系列の局面列。末尾は最後の指し手の後の局面" },
  "エラー": { "std::invalid_argument": "合法手でない指し手がある" },
  "補足": [
    "返す履歴は SearchHistoryView に渡せる（末尾が現在局面と一致する #217 の不変条件を満たす）",
    "各局面は手数を含めて保持する。千日手の同一性の判定は Core の adjudicate_repetition が手数を無視して行う"
  ]
}
*/
[[nodiscard]] std::vector<Position> replay_usi_history(
    const Position& initial,
    std::span<const std::string> moves);

} // namespace kadoka::shogi
