#pragma once

#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace kadoka::shogi {

struct Hands {
    // Pawn, Lance, Knight, Silver, Gold, Bishop, Rook
    std::array<std::uint8_t, 7> black{};
    std::array<std::uint8_t, 7> white{};
};

class Position {
public:
    Position();

    [[nodiscard]] static Position startpos();
    [[nodiscard]] static Position from_sfen(std::string_view sfen);

    [[nodiscard]] const Board& board() const noexcept { return board_; }
    [[nodiscard]] const Hands& hands() const noexcept { return hands_; }
    [[nodiscard]] Color side_to_move() const noexcept { return side_to_move_; }
    [[nodiscard]] std::uint32_t ply() const noexcept { return ply_; }

    [[nodiscard]] const Piece& at(Square square) const;
    [[nodiscard]] std::uint8_t hand_count(Color color, PieceType type) const;
    [[nodiscard]] Position after_move(const Move& move) const;
    // {
    //   責務: [color_flipped: 先後を入れ替えた局面を作る（盤を180度回転し、駒の色・持ち駒・手番を入れ替える）],
    //   処理: [各マスの添字 i を 80 - i へ移す] [駒の色を反転する] [持ち駒の黒と白を入れ替える] [手番を反転する] [手数は保つ],
    //   引数: [なし],
    //   戻り値: [反転した局面（元の局面は変えない）],
    //   補足: [2回反転すると元の局面に戻る] [合法性は変わらない（盤の対称な写しのため）]
    // }
    [[nodiscard]] Position color_flipped() const;
    // {
    //   責務: [hash: 盤・双方の持駒・手番から局面の鍵を作る（Zobrist方式、手数は含まない）],
    //   処理: [1: 空でない各マスの駒の鍵を排他的論理和で足す] [2: 枚数が1以上の持ち駒の鍵を足す] [3: 後手番なら手番の鍵を足す],
    //   引数: [なし],
    //   戻り値: [key: 局面の鍵],
    //   副作用: [なし],
    //   エラー: [なし],
    //   補足: [衝突は起こり得る。置換表などの性能用で、合法性や規則判定の正本ではない] [乱数表は固定の種で作るため同じbuildで同じ値]
    // }
    [[nodiscard]] std::uint64_t hash() const;
    [[nodiscard]] std::string to_sfen() const;

private:
    [[nodiscard]] static std::size_t index_of(Square square);

    Board board_{};
    Hands hands_{};
    Color side_to_move_{Color::Black};
    std::uint32_t ply_{1};
};

} // namespace kadoka::shogi
