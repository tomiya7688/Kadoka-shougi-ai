#pragma once

#include "kadoka/types.hpp"

#include <cstddef>
#include <string>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "same_move": "2つの指し手が移動元・移動先・打つ駒・成りで一致するかを判定する" },
  "処理": [
    "移動元の有無と座標を比べる",
    "移動先、打つ駒、成りを比べる"
  ],
  "引数": { "lhs": "比較する一方の指し手", "rhs": "比較するもう一方の指し手" },
  "戻り値": { "same": "一致すれば true" },
  "補足": [ "Move に等値比較が無いため、ここで比べる" ]
} */
inline bool same_move(const Move& lhs, const Move& rhs) {
    if (lhs.from.has_value() != rhs.from.has_value()) {
        return false;
    }
    if (lhs.from.has_value() && !(*lhs.from == *rhs.from)) {
        return false;
    }
    return lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/* {
  "責務": { "move_usi": "指し手を USI 形式の文字列にする（ログと trace 用）" },
  "処理": [
    "打つ手は駒文字と '*' と移動先を並べる",
    "通常の手は移動元と移動先を並べ、成りなら '+' を付ける"
  ],
  "引数": { "move": "文字列にする指し手" },
  "戻り値": { "usi": "USI 形式の文字列" },
  "補足": [ "内部表現の確認用で、Core の move_to_usi と同じ書式を目指す" ]
} */
inline std::string move_usi(const Move& move) {
    static constexpr const char* kDropLetters = "?PLNSGBR";
    std::string text;
    auto square_text = [](Square square) {
        std::string value;
        value.push_back(static_cast<char>('0' + square.file));
        value.push_back(static_cast<char>('a' + square.rank - 1));
        return value;
    };
    if (move.is_drop()) {
        const auto index = static_cast<std::size_t>(move.drop_piece);
        text.push_back(index < 8U ? kDropLetters[index] : '?');
        text.push_back('*');
        text += square_text(move.to);
        return text;
    }
    text += square_text(*move.from);
    text += square_text(move.to);
    if (move.promote) {
        text.push_back('+');
    }
    return text;
}

/* {
  "責務": { "in_promotion_zone": "段が手番側の敵陣（成れる段）に入るかを判定する" },
  "処理": [
    "先手は1〜3段、後手は7〜9段を敵陣とする",
    "段が範囲内なら true を返す"
  ],
  "引数": { "color": "手番側の色", "rank": "判定する段（1〜9）" },
  "戻り値": { "inside": "敵陣なら true" },
  "補足": [ "成りの判断は Kadoka の知覚に基づく近似であり、Core の規則とは一致しない場合がある" ]
} */
inline bool in_promotion_zone(Color color, std::uint8_t rank) {
    return color == Color::Black ? rank <= 3U : rank >= 7U;
}

/* {
  "責務": { "can_promote_kind": "駒の種類が成れる種類か（金・玉・成駒以外か）を判定する" },
  "処理": ["歩・香・桂・銀・角・飛だけを true とする"],
  "引数": { "type": "判定する駒の種類" },
  "戻り値": { "promotable": "成れる種類なら true" },
  "補足": [ "成りの禁止条件（行き所のない駒など）は知覚しない" ]
} */
inline bool can_promote_kind(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
    case PieceType::Lance:
    case PieceType::Knight:
    case PieceType::Silver:
    case PieceType::Bishop:
    case PieceType::Rook:
        return true;
    default:
        return false;
    }
}

} // namespace kadoka::shogi::obake_kadoka
