#include "kadoka/position.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka;

// {
//   責務: [require: 条件が偽なら例外で失敗を報告する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   エラー: [条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [test_flip_moves_pieces_and_swaps_colors: 盤の駒が180度回転し色が入れ替わることを確かめる],
//   処理: [1: 黒玉5i・黒歩2g・白玉5a相当の非対称な局面を作る] [2: 先後反転する] [3: 玉の位置と色、歩の位置と色を確かめる] [4: 空きマスが空のままか確かめる],
//   エラー: [期待と違えばruntime_error]
// }
void test_flip_moves_pieces_and_swaps_colors() {
    const auto original = shogi::Position::from_sfen("4k4/9/9/9/9/9/7P1/9/4K4 b 2P3p 7");
    const auto flipped = original.color_flipped();

    const auto king_black_before = original.at(shogi::Square{5, 9});
    require(king_black_before.type == shogi::PieceType::King && king_black_before.color == shogi::Color::Black,
            "original black king must be on 5i");

    const auto king = flipped.at(shogi::Square{5, 1});
    require(king.type == shogi::PieceType::King && king.color == shogi::Color::White,
            "flipped white king must be on 5a");

    const auto pawn = flipped.at(shogi::Square{8, 3});
    require(pawn.type == shogi::PieceType::Pawn && pawn.color == shogi::Color::White,
            "black pawn on 2g must become a white pawn on 8c");

    require(flipped.at(shogi::Square{2, 7}).empty(), "the original pawn square must be empty after the flip");
}

// {
//   責務: [test_flip_swaps_hands_side_and_keeps_ply: 持ち駒の黒白・手番の入れ替えと手数の保持を確かめる],
//   処理: [1: 黒2歩・白3歩の局面を反転する] [2: 持ち駒が入れ替わるか確かめる] [3: 手番と手数を確かめる],
//   エラー: [期待と違えばruntime_error]
// }
void test_flip_swaps_hands_side_and_keeps_ply() {
    const auto original = shogi::Position::from_sfen("4k4/9/9/9/9/9/7P1/9/4K4 b 2P3p 7");
    const auto flipped = original.color_flipped();

    require(flipped.hand_count(shogi::Color::Black, shogi::PieceType::Pawn) == 3,
            "black hand after the flip must be the original white hand");
    require(flipped.hand_count(shogi::Color::White, shogi::PieceType::Pawn) == 2,
            "white hand after the flip must be the original black hand");
    require(flipped.side_to_move() == shogi::Color::White, "side to move must be inverted");
    require(flipped.ply() == original.ply(), "ply must be kept");
}

// {
//   責務: [test_flip_is_an_involution: 2回反転すると元の局面に戻ることを確かめる],
//   処理: [1: 局面を2回反転する] [2: SFENが元と一致するか確かめる],
//   エラー: [期待と違えばruntime_error]
// }
void test_flip_is_an_involution() {
    const auto original = shogi::Position::from_sfen("4k4/9/9/9/9/9/7P1/9/4K4 b 2P3p 7");
    require(original.color_flipped().color_flipped().to_sfen() == original.to_sfen(),
            "flipping twice must restore the original position");
}

} // namespace

// {
//   責務: [main: 先後反転の試験を順に実行し、失敗時は終了コードを1にする],
//   戻り値: [0: 全て成功] [1: いずれか失敗]
// }
int main() {
    try {
        test_flip_moves_pieces_and_swaps_colors();
        test_flip_swaps_hands_side_and_keeps_ply();
        test_flip_is_an_involution();
    } catch (const std::exception& error) {
        std::cerr << "position_color_flip_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "position_color_flip_test passed\n";
    return 0;
}
