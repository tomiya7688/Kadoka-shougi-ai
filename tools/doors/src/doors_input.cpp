#include "kadoka/doors/doors_input.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace kadoka::shogi::doors {

namespace {

// 持ち駒の種類番号と Core の駒種の対応（歩・香・桂・銀・金・角・飛）
constexpr std::array<PieceType, kHandTypeCount> kHandTypes{
    PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
    PieceType::Gold, PieceType::Bishop, PieceType::Rook,
};

// 駒種の数（None を除く）。先後で同じ数の分類を使う
constexpr std::size_t kPieceTypeCount = 14;

} // namespace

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
std::size_t board_index(Square square) {
    if (!square.valid()) {
        throw std::out_of_range("square must be inside the 9x9 board");
    }
    return (static_cast<std::size_t>(square.rank) - 1U) * 9U + (static_cast<std::size_t>(square.file) - 1U);
}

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
std::size_t square_class(const Piece& piece) {
    if (piece.empty()) {
        return 0;
    }
    const auto type = static_cast<std::size_t>(piece.type);
    // 先手は 1..14、後手は 15..28 へ写す
    return piece.color == Color::Black ? type : kPieceTypeCount + type;
}

/*
{
  "責務": { "hand_max_count": "持ち駒の種類ごとの上限枚数を返す（正規化の分母に使う）" },
  "引数": { "index": "持ち駒の種類番号 0..6（歩・香・桂・銀・金・角・飛の順）" },
  "戻り値": { "max": "上限枚数。範囲外は 1 を返す" },
  "補足": ["上限は駒の総数から決まる値（歩 18、香・桂・銀・金 4、角・飛 2）"]
}
*/
unsigned hand_max_count(std::size_t index) {
    // 歩 18、香・桂・銀・金 4、角・飛 2
    constexpr std::array<unsigned, kHandTypeCount> kMax{18, 4, 4, 4, 4, 2, 2};
    return index < kHandTypeCount ? kMax[index] : 1U;
}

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
std::vector<float> encode_low_level_input(const Position& position) {
    std::vector<float> features(kDoorsInputDim, 0.0F);
    const Board& board = position.board();

    // 盤面: マスごとに分類番号の位置だけを 1 にする
    for (std::size_t square = 0; square < board.size(); ++square) {
        const std::size_t klass = square_class(board[square]);
        features[square * kSquareClassCount + klass] = 1.0F;
    }

    // 持ち駒: 先手 7 種、後手 7 種を上限で正規化する
    const std::size_t hand_offset = 81 * kSquareClassCount;
    for (std::size_t index = 0; index < kHandTypeCount; ++index) {
        const unsigned max_count = hand_max_count(index);
        const auto black = static_cast<float>(position.hand_count(Color::Black, kHandTypes[index]));
        const auto white = static_cast<float>(position.hand_count(Color::White, kHandTypes[index]));
        features[hand_offset + index] = black / static_cast<float>(max_count);
        features[hand_offset + kHandTypeCount + index] = white / static_cast<float>(max_count);
    }

    // 手番: 先手なら 1 番目、後手なら 2 番目を 1 にする
    const std::size_t turn_offset = hand_offset + 2 * kHandTypeCount;
    features[turn_offset + (position.side_to_move() == Color::Black ? 0U : 1U)] = 1.0F;
    return features;
}

} // namespace kadoka::shogi::doors
