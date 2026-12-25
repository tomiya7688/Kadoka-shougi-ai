#include "kadoka/learned_world_model_bridge.hpp"

#include "kadoka/movegen.hpp"

#include <stdexcept>

using namespace kadoka::shogi;

namespace {

// {
//   責務: [check: 成功条件が偽なら例外を送出する（Release設定でも有効な判定）],
//   引数: [condition: 成功条件],
//   戻り値: [なし。失敗時は runtime_error]
// }
void check(bool condition) {
    if (!condition)
        throw std::runtime_error("learned_world_model_bridge_test assertion failed");
}

// {
//   責務: [make_move: 試験用の手を組み立てる],
//   引数: [from: 移動元（打ち駒なら空）], [to: 移動先], [drop: 打つ駒], [promote: 成りかどうか],
//   戻り値: [組み立てた手]
// }
Move make_move(std::optional<Square> from, Square to, PieceType drop, bool promote) {
    Move move{};
    move.from = from;
    move.to = to;
    move.drop_piece = drop;
    move.promote = promote;
    return move;
}

// {
//   責務: [test_every_legal_move_accepted: 初期局面の全合法手が受理されることを確かめる],
//   処理: [合法手を生成し、各手を判定関数に渡して true を期待する]
// }
void test_every_legal_move_accepted() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(position);
    check(!legal.empty());
    for (const Move& move : legal) {
        check(is_full_engine_legal_move(position, move));
    }
}

// {
//   責務: [test_rejects_drop_without_piece_in_hand: 持ち駒にない駒の打ち手を拒否することを確かめる],
//   処理: [初期局面（持ち駒なし）で飛車の打ち手を渡し、false を期待する]
// }
void test_rejects_drop_without_piece_in_hand() {
    const Position position = Position::startpos();
    const Move drop = make_move(std::nullopt, Square{5, 5}, PieceType::Rook, false);
    check(!is_full_engine_legal_move(position, drop));
}

// {
//   責務: [test_rejects_move_from_empty_square: 駒のない升からの移動を拒否することを確かめる],
//   処理: [初期局面の中央（5五）から5四への移動を渡し、false を期待する]
// }
void test_rejects_move_from_empty_square() {
    const Position position = Position::startpos();
    const Move move = make_move(Square{5, 5}, Square{5, 4}, PieceType::None, false);
    check(!is_full_engine_legal_move(position, move));
}

// {
//   責務: [test_rejects_pawn_jump: 歩が2マス進む手を拒否することを確かめる],
//   処理: [初期局面の7七の歩を7五へ動かす手を渡し、false を期待する]
// }
void test_rejects_pawn_jump() {
    const Position position = Position::startpos();
    const Move move = make_move(Square{7, 7}, Square{7, 5}, PieceType::None, false);
    check(!is_full_engine_legal_move(position, move));
}

} // namespace

int main() {
    test_every_legal_move_accepted();
    test_rejects_drop_without_piece_in_hand();
    test_rejects_move_from_empty_square();
    test_rejects_pawn_jump();
    return 0;
}
