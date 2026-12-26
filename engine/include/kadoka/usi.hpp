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
  "責務": { "build_usi_history": "初期局面と USI の指し手列から、canonical な局面履歴（#217 の SearchHistoryView 用）を作る" },
  "処理": [
    "初期局面を履歴の先頭に入れる",
    "各指し手を move_from_usi で合法手に変換し、適用した後の局面を履歴の末尾に足す",
    "途中で合法手に変換できない手があれば、そこで例外を投げる"
  ],
  "引数": {
    "initial": "指し手列を適用する前の初期局面（startpos または sfen の局面）",
    "moves": "USI の指し手文字列の列（position コマンドの moves の後ろ）"
  },
  "戻り値": { "history": "初期局面から最後の手を適用した後の局面までの時系列。要素数は moves の数 + 1" },
  "エラー": { "std::invalid_argument": "合法手に変換できない指し手がある" },
  "副作用": { "なし": "引数を変更しない。戻り値のためにメモリを確保する" },
  "補足": [
    "末尾の局面は、同じ指し手列を適用した局面と盤面・持ち駒・手番で一致する",
    "出来上がった履歴は SearchHistoryView へ読み取り専用で渡す（寿命は呼び出し側が保証する）",
    "USI の position コマンドの解釈そのものは行わない（tools/usi_engine 側の責務）"
  ]
}
*/
[[nodiscard]] std::vector<Position> build_usi_history(const Position& initial, std::span<const std::string> moves);

} // namespace kadoka::shogi
