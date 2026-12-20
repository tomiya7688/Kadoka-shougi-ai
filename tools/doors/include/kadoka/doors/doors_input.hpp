#pragma once

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::shogi::doors {

// 盤面1マスの分類数。空 1 種と、先後 × 駒種 14 種（成駒を含む）の計 29 種。
inline constexpr std::size_t kSquareClassCount = 29;
// 持ち駒の種類数。歩・香・桂・銀・金・角・飛の 7 種。
inline constexpr std::size_t kHandTypeCount = 7;
// 入力ベクトルの次元。盤 81×29 の one-hot、持ち駒 2×7 の正規化数、手番 2 の one-hot の順。
inline constexpr std::size_t kDoorsInputDim = 81 * kSquareClassCount + 2 * kHandTypeCount + 2;

/*
{
  "責務": { "encode_low_level_input": "局面を、盤面・持ち駒・手番だけからなる低水準の数値ベクトルへ変換する" },
  "処理": [
    "マスごとに空・先手駒・後手駒を 29 種の one-hot で表す（駒種・所有者・成りの情報を 1 つの分類に含む）",
    "持ち駒は先後 7 種の枚数を各駒種の上限で割った値にする",
    "手番は先手・後手の one-hot にする",
    "手数・千日手・棋譜履歴は入力に含めない（最初の baseline は局面の現在状態だけを使う）"
  ],
  "引数": { "position": "変換する局面" },
  "戻り値": { "features": "次元 kDoorsInputDim の float 列。順序は盤 81 マス（Board の添字順）、持ち駒、手番" },
  "補足": [
    "意味付きの特徴（王の安全・駒得・利きなど）は一切加えない",
    "同じ盤面・持ち駒・手番なら手数に関係なく同じ結果になる（単体試験で確かめる）"
  ]
}
*/
[[nodiscard]] std::vector<float> encode_low_level_input(const Position& position);

/*
{
  "責務": { "square_class": "駒 1 つを盤面分類の番号 0..28 へ変換する" },
  "処理": [
    "空なら 0 を返す",
    "先手の駒種 t（1..14）は t、後手の駒種は 14 + t とする"
  ],
  "引数": { "piece": "分類する駒（空・先後・駒種）" },
  "戻り値": { "klass": "0 以上 kSquareClassCount 未満の分類番号" },
  "補足": ["駒種が None 以外で範囲外の値は想定しない（Core の Position は範囲内のみを保持する）"]
}
*/
[[nodiscard]] std::size_t square_class(const Piece& piece);

/*
{
  "責務": { "hand_max_count": "持ち駒の種類ごとの上限枚数を返す（正規化の分母に使う）" },
  "引数": { "index": "持ち駒の種類番号 0..6（歩・香・桂・銀・金・角・飛の順）" },
  "戻り値": { "max": "上限枚数。範囲外は 1 を返す" },
  "補足": ["上限は駒の総数から決まる値（歩 18、香・桂・銀・金 4、角・飛 2）"]
}
*/
[[nodiscard]] unsigned hand_max_count(std::size_t index);

/*
{
  "責務": { "board_index": "マス座標を Board の添字 0..80 へ写す（Position::index_of と同じ式）" },
  "処理": ["(rank - 1) × 9 + (file - 1) を返す"],
  "引数": { "square": "マス座標（file・rank は 1..9）" },
  "戻り値": { "index": "Board の添字" },
  "エラー": { "std::out_of_range": "マスが盤外" },
  "補足": ["Position::index_of は非公開のため、この関数で同じ式を使う"]
}
*/
[[nodiscard]] std::size_t board_index(Square square);

} // namespace kadoka::shogi::doors
