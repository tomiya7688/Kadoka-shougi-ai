#include "kadoka/mamba/move_token.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <tuple>

namespace kadoka::mamba {

namespace {

// 駒の種類の one-hot の幅（None を含む 0〜Dragon の 15 種）
constexpr std::size_t kPieceKinds = 15;
// 手数の正規化の上限（仮の値 #550）
constexpr float kPlyCap = 512.0f;
// 駒数の正規化の上限（歩の総数に近い値。仮の値 #550）
constexpr float kCountCap = 18.0f;

// 盤上の駒の種類の番号の最大（Dragon）。one-hot の幅 kPieceKinds に収まることを確かめる
static_assert(static_cast<std::size_t>(shogi::PieceType::Dragon) < kPieceKinds,
              "PieceType must fit in the one-hot width");
// 持ち駒の種類の数（歩から飛まで 7 種）。局面の要約の持ち駒の並べ方の前提
static_assert(std::tuple_size_v<decltype(shogi::Hands::black)> == 7, "hand kinds must be 7 (Pawn..Rook)");
// 盤上の駒の種類（1〜14）を先後に並べた 28 要素と、持ち駒 14 要素、手番 2 要素の合計
static_assert(28 + 2 * 7 + 2 == kBoardTokenDim, "board token layout must match kBoardTokenDim");
static_assert(static_cast<std::size_t>(shogi::PieceType::Dragon) == 14,
              "board piece kinds 1..14 must be 14 kinds per color");

/*
{
  "責務": { "one_hot": "駒の種類を幅 kPieceKinds の one-hot ベクトルとして target に書き込む" },
  "処理": ["種類の番号の位置だけを 1 にし、残りは 0 のままにする"],
  "引数": {
    "target": "書き込み先（先頭から kPieceKinds 要素を使う）",
    "type": "駒の種類"
  },
  "戻り値": {},
  "副作用": { "target": "one-hot を書き込む" },
  "エラー": {}
}
*/
void one_hot(float* target, shogi::PieceType type) {
    target[static_cast<std::size_t>(type)] = 1.0f;
}

/*
{
  "責務": { "normalize_coordinate": "筋または段（1〜9）を 0〜1 の値にする" },
  "引数": { "value": "筋または段（1〜9）" },
  "戻り値": { "value": "(value - 1) / 8 の値" },
  "副作用": {},
  "エラー": {}
}
*/
float normalize_coordinate(std::uint8_t value) {
    return static_cast<float>(value - 1) / 8.0f;
}

} // namespace

std::vector<float> encode_move_token(const shogi::Position& before, const shogi::Move& move) {
    if (!move.to.valid()) {
        throw std::invalid_argument("move destination is invalid");
    }
    if (!move.is_drop() && !move.from->valid()) {
        throw std::invalid_argument("move source is invalid");
    }
    // 移動元が空の升を指す手は、動かす駒が無いので特徴にできない
    if (!move.is_drop() && before.at(*move.from).empty()) {
        throw std::invalid_argument("move source is empty");
    }

    std::vector<float> token(kMoveTokenDim, 0.0f);
    float* moved = token.data();
    float* captured = token.data() + kPieceKinds;
    float* coords = token.data() + 2 * kPieceKinds;
    float* flags = coords + 4;

    // 動かした駒（打つ時は持ち駒の種類）
    const shogi::PieceType moved_type = move.is_drop() ? move.drop_piece : before.at(*move.from).type;
    one_hot(moved, moved_type);

    // 取った駒（移動先に相手の駒があれば、その種類）
    const shogi::Piece& target = before.at(move.to);
    if (!target.empty()) {
        one_hot(captured, target.type);
    }

    // 移動元（打つ時は0）と移動先の筋段
    if (!move.is_drop()) {
        coords[0] = normalize_coordinate(move.from->file);
        coords[1] = normalize_coordinate(move.from->rank);
    }
    coords[2] = normalize_coordinate(move.to.file);
    coords[3] = normalize_coordinate(move.to.rank);

    // 打つ・成る・手番（先手なら1）・手数
    flags[0] = move.is_drop() ? 1.0f : 0.0f;
    flags[1] = move.promote ? 1.0f : 0.0f;
    flags[2] = before.side_to_move() == shogi::Color::Black ? 1.0f : 0.0f;
    flags[3] = std::min(static_cast<float>(before.ply()), kPlyCap) / kPlyCap;
    return token;
}

std::vector<float> encode_board_token(const shogi::Position& position) {
    std::vector<float> token(kBoardTokenDim, 0.0f);

    // 盤上の駒数（先後・種類ごと。種類 1〜14 の 14 種を先後で 28 要素に並べる）
    for (const shogi::Piece& piece : position.board()) {
        if (piece.empty()) {
            continue;
        }
        const std::size_t color_offset = piece.color == shogi::Color::Black ? 0 : 14;
        const std::size_t index = color_offset + static_cast<std::size_t>(piece.type) - 1;
        token[index] += 1.0f / kCountCap;
    }

    // 持ち駒数（先後・持ち駒の種類ごと。歩から飛までの 7 種）
    const shogi::Hands& hands = position.hands();
    for (std::size_t kind = 0; kind < hands.black.size(); ++kind) {
        token[28 + kind] = static_cast<float>(hands.black[kind]) / kCountCap;
        token[35 + kind] = static_cast<float>(hands.white[kind]) / kCountCap;
    }

    // 手番の one-hot
    token[42 + (position.side_to_move() == shogi::Color::Black ? 0 : 1)] = 1.0f;
    return token;
}

} // namespace kadoka::mamba
