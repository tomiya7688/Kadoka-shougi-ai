#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <iostream>
#include <set>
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
//   責務: [test_same_position_same_hash: 手数だけが違う同じ局面が同じ鍵になることを確かめる],
//   処理: [1: 同じ盤・持駒・手番で手数が違う2つの局面を作る] [2: 鍵が等しいことを確かめる] [3: 作り直しても同じ鍵になることを確かめる],
//   エラー: [期待と違えばruntime_error]
// }
void test_same_position_same_hash() {
    const auto a = shogi::Position::from_sfen("4k4/9/9/9/9/9/7P1/9/4K4 b 2P3p 7");
    const auto b = shogi::Position::from_sfen("4k4/9/9/9/9/9/7P1/9/4K4 b 2P3p 120");
    require(a.hash() == b.hash(), "positions that differ only by ply must have the same hash");
    require(a.hash() == a.hash(), "hash must be stable across calls");
}

// {
//   責務: [test_hash_reflects_side_hand_and_board: 手番・持駒・盤の違いが鍵に反映されることを確かめる],
//   処理: [1: 手番だけが違う局面の鍵が違うことを確かめる] [2: 持駒の枚数だけが違う局面の鍵が違うことを確かめる] [3: 盤の駒の位置だけが違う局面の鍵が違うことを確かめる],
//   エラー: [期待と違えばruntime_error]
// }
void test_hash_reflects_side_hand_and_board() {
    const auto black = shogi::Position::from_sfen("4k4/9/9/9/9/9/7P1/9/4K4 b 2P3p 1");
    const auto white = shogi::Position::from_sfen("4k4/9/9/9/9/9/7P1/9/4K4 w 2P3p 1");
    require(black.hash() != white.hash(), "side to move must change the hash");

    const auto one_pawn = shogi::Position::from_sfen("4k4/9/9/9/9/9/7P1/9/4K4 b P 1");
    const auto two_pawns = shogi::Position::from_sfen("4k4/9/9/9/9/9/7P1/9/4K4 b 2P 1");
    require(one_pawn.hash() != two_pawns.hash(), "hand count must change the hash");

    const auto moved = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/6P2/4K4 b 2P3p 1");
    require(black.hash() != moved.hash(), "piece square must change the hash");
}

// {
//   責務: [test_flip_changes_hash_and_twice_restores: 先後反転で鍵が変わり、2回反転で元に戻ることを確かめる],
//   処理: [1: 非対称な局面を反転する] [2: 反転後の鍵が元と違うことを確かめる] [3: 2回反転の鍵が元と等しいことを確かめる],
//   エラー: [期待と違えばruntime_error]
// }
void test_flip_changes_hash_and_twice_restores() {
    const auto original = shogi::Position::from_sfen("4k4/9/9/9/9/9/7P1/9/4K4 b 2P3p 7");
    require(original.color_flipped().hash() != original.hash(), "flipped position must have a different hash here");
    require(original.color_flipped().color_flipped().hash() == original.hash(), "two flips must restore the same hash");
}

// {
//   責務: [test_children_have_distinct_hashes: 初期局面の合法手の後の局面が互いに違う鍵になることを確かめる],
//   処理: [1: 初期局面の合法手を生成する] [2: 各手の後の局面の鍵を集める] [3: 鍵の数が手の数と等しいことを確かめる],
//   エラー: [期待と違えばruntime_error]
// }
void test_children_have_distinct_hashes() {
    const auto start = shogi::Position::startpos();
    const auto moves = shogi::generate_legal_moves(start);
    require(moves.size() == 30U, "startpos must have 30 legal moves");

    std::set<std::uint64_t> keys;
    for (const auto& move : moves)
        keys.insert(start.after_move(move).hash());
    require(keys.size() == moves.size(), "child positions of startpos must have distinct hashes");
    require(start.hash() == shogi::Position::from_sfen(start.to_sfen()).hash(), "hash must survive an SFEN round trip");
}

} // namespace

int main() {
    try {
        test_same_position_same_hash();
        test_hash_reflects_side_hand_and_board();
        test_flip_changes_hash_and_twice_restores();
        test_children_have_distinct_hashes();
    } catch (const std::exception& error) {
        std::cerr << "position_hash_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "position_hash_test passed\n";
    return 0;
}
