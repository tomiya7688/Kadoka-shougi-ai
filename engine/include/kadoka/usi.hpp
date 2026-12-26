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
  "責務": { "history_from_usi_position": "USI の position コマンドから、初期局面と各合法手の後の局面を時系列で復元する（履歴つき探索の canonical history の構築）" },
  "処理": [
    "空白で区切ってトークンにする。先頭は position でなければならない",
    "startpos、または sfen の後ろの4トークンを初期局面として読む",
    "moves の後ろの各 USI 指し手を、その時点の局面の合法手と照合する",
    "照合できた手ごとに after_move で次の局面を作り、履歴へ追加する"
  ],
  "引数": { "command": "position で始まる USI コマンド全体（例: position startpos moves 7g7f 3c3d）" },
  "戻り値": { "history": "初期局面から、すべての指し手を適用した局面までの時系列の局面列。末尾は現在局面" },
  "副作用": { "なし": "引数を変更しない。履歴のための局面列を新しく作る" },
  "エラー": {
    "std::invalid_argument": "position で始まらない、局面の指定が不正、moves の前に不明な語がある、または指し手が合法手に無い"
  },
  "補足": [
    "返す履歴は search(SearchRequest) の不変条件を満たす（末尾が現在局面と一致する）",
    "手数（ply）は Position::from_sfen と after_move の規則に従う"
  ]
}
*/
[[nodiscard]] std::vector<Position> history_from_usi_position(std::string_view command);

} // namespace kadoka::shogi
