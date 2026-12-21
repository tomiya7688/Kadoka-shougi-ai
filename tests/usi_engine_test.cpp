#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <cassert>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

using kadoka::shogi::generate_legal_moves;
using kadoka::shogi::Move;
using kadoka::shogi::move_from_usi;
using kadoka::shogi::move_to_usi;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

namespace {

/*
{
  "責務": { "same_move": "2つの指し手が同じ手かを比べる" },
  "引数": {
    "left": "比較する一方の手",
    "right": "比較するもう一方の手"
  },
  "戻り値": { "same": "移動元・移動先・駒種・成りがすべて一致すれば true" }
}
*/
bool same_move(const Move& left, const Move& right) {
    return left.from == right.from && left.to == right.to && left.drop_piece == right.drop_piece &&
           left.promote == right.promote;
}

/*
{
  "責務": { "check_round_trip": "局面の全合法手について、文字列化して戻すと同じ手になることを検査する" },
  "引数": { "position": "検査する局面" },
  "戻り値": { "count": "検査した合法手の数" }
}
*/
std::size_t check_round_trip(const Position& position) {
    const std::vector<Move> legal = generate_legal_moves(position);
    for (const Move& move : legal) {
        const std::string text = move_to_usi(move);
        assert(!text.empty());
        const auto back = move_from_usi(position, text);
        assert(back.has_value());
        assert(same_move(*back, move));
    }
    return legal.size();
}

} // namespace

int main() {
    // 通常手・成り・打ちの文字列化。
    {
        assert(move_to_usi(Move{Square{7, 7}, Square{7, 6}, PieceType::None, false}) == "7g7f");
        assert(move_to_usi(Move{Square{2, 3}, Square{2, 2}, PieceType::None, true}) == "2c2b+");
        assert(move_to_usi(Move{std::nullopt, Square{5, 5}, PieceType::Pawn, false}) == "P*5e");
        assert(move_to_usi(Move{std::nullopt, Square{1, 1}, PieceType::Rook, false}) == "R*1a");
        assert(move_to_usi(Move{std::nullopt, Square{9, 9}, PieceType::Bishop, false}) == "B*9i");
        assert(move_to_usi(Move{std::nullopt, Square{3, 4}, PieceType::Gold, false}) == "G*3d");
        // 表せない指し手は空文字列になる。
        assert(move_to_usi(Move{std::nullopt, Square{0, 0}, PieceType::Pawn, false}).empty());
        assert(move_to_usi(Move{std::nullopt, Square{5, 5}, PieceType::King, false}).empty());
    }

    // 開始局面の全合法手が往復する。
    { assert(check_round_trip(Position::startpos()) == 30); }

    // 成りを含む局面の全合法手が往復し、成りの手が文字列で指定できる。
    {
        const Position position = Position::from_sfen("9/9/9/4P4/9/9/9/9/9 b - 1");
        assert(check_round_trip(position) == 2);
        const auto promote = move_from_usi(position, "5d5c+");
        assert(promote.has_value() && promote->promote);
        const auto plain = move_from_usi(position, "5d5c");
        assert(plain.has_value() && !plain->promote);
    }

    // 打ちを含む局面の全合法手が往復し、7 種類の打ちが現れる。
    {
        const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b RBGSNLP 1");
        check_round_trip(position);
        for (const PieceType type : {PieceType::Pawn, PieceType::Lance, PieceType::Knight, PieceType::Silver,
                                     PieceType::Gold, PieceType::Bishop, PieceType::Rook}) {
            bool found = false;
            for (const Move& move : generate_legal_moves(position)) {
                found = found || (move.is_drop() && move.drop_piece == type);
            }
            assert(found);
        }
        const auto drop = move_from_usi(position, "R*5e");
        assert(drop.has_value() && drop->is_drop() && drop->drop_piece == PieceType::Rook);
    }

    // 不正な文字列・非合法手・形式不正は nullopt になる。
    {
        const Position startpos = Position::startpos();
        const std::vector<std::string> invalid = {
            "",      // 空文字列
            "7g7",   // 短すぎる
            "7g7f7", // 余分な文字
            "7G7F",  // 大文字の筋と段は受け付けない
            "0g0f",  // 筋が範囲外
            "7z7f",  // 段が範囲外
            "7g7f+", // 歩は 7f で成れない
            "7g7e",  // 非合法手（歩の2マス移動）
            "5i5a",  // 玉が移動できない
            "P*5e",  // 持ち駒が無い
            "P*5",   // 打つ升が不完全
            "P*5e+", // 打ちに成りの記号は付けられない
            "K*5e",  // 玉は打てない
            "xxxx",  // 無効な形式
        };
        for (const std::string& text : invalid) {
            assert(!move_from_usi(startpos, text).has_value());
        }
        assert(move_from_usi(startpos, "7g7f").has_value());
    }

    return 0;
}
