#include "kadoka/weed/shared_schema.hpp"

#include <stdexcept>

namespace kadoka::weed {

using kadoka::shogi::Color;
using kadoka::shogi::PieceType;
using kadoka::shogi::Square;

namespace {

// 持ち駒の枚数を割る数（歩の最大枚数。#397 の値と同じ。仮の値 #398）
constexpr float kHandMaxCount = 18.0f;

/*
{
  "責務": {"square_index": "升を 9 x (段-1) + (9-筋) の番号にする"},
  "処理": ["1: 升の範囲を確認する", "2: 番号を計算する"],
  "引数": {"square": "升"},
  "戻り値": "0〜80 の番号",
  "エラー": "盤外なら std::invalid_argument"
}
*/
uint32_t square_index(const Square square) {
    if (!square.valid())
        throw std::invalid_argument("升が盤外です");
    return (square.rank - 1u) * kBoardSide + (kBoardSide - square.file);
}

} // namespace

std::vector<float> encode_position(const kadoka::shogi::Position& position) {
    std::vector<float> planes(static_cast<std::size_t>(kFeaturePlanes) * kBoardSquares, 0.0f);
    for (uint8_t rank = 1; rank <= kBoardSide; ++rank) {
        for (uint8_t file = 1; file <= kBoardSide; ++file) {
            const auto& piece = position.at(Square{file, rank});
            if (piece.empty())
                continue;
            // 共有の並びは P L N S G B R、成り駒6種、玉の順
            const auto type = static_cast<uint32_t>(piece.type);
            const auto king = static_cast<uint32_t>(PieceType::King);
            const uint32_t kind = type < king ? type - 1u : (type == king ? 13u : type - 2u);
            const uint32_t plane = kind + (piece.color == Color::Black ? 0u : 14u);
            planes[plane * kBoardSquares + square_index(Square{file, rank})] = 1.0f;
        }
    }
    /*
    {
      "責務": {"fill": "1面を同じ値で埋める"},
      "処理": ["1: 指定の面の81升へ値を書く"],
      "引数": {"plane": "面の番号", "value": "値"},
      "戻り値": []
    }
    */
    const auto fill = [&planes](const uint32_t plane, const float value) {
        for (uint32_t s = 0; s < kBoardSquares; ++s)
            planes[plane * kBoardSquares + s] = value;
    };
    for (uint32_t kind = 0; kind < 7; ++kind) {
        fill(28 + kind, static_cast<float>(position.hands().black[kind]) / kHandMaxCount);
        fill(35 + kind, static_cast<float>(position.hands().white[kind]) / kHandMaxCount);
    }
    if (position.side_to_move() == Color::Black)
        fill(42, 1.0f);
    return planes;
}

uint32_t action_index(const kadoka::shogi::Move& move) {
    if (move.is_drop()) {
        const auto type = static_cast<uint32_t>(move.drop_piece);
        if (type < 1 || type > 7)
            throw std::invalid_argument("打つ駒の種類が不正です");
        return kBoardSquares * kBoardSquares * 2 + (type - 1) * kBoardSquares + square_index(move.to);
    }
    return (square_index(*move.from) * kBoardSquares + square_index(move.to)) * 2 + (move.promote ? 1u : 0u);
}

} // namespace kadoka::weed
