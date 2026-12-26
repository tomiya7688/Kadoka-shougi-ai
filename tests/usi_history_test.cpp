#undef NDEBUG
#include "kadoka/engine.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <cassert>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;

namespace {

// 玉を往復させる4手の循環（王手を伴わない）を n 回繰り返す USI の指し手列を作る
std::string king_shuffle_moves(int cycles) {
    std::string moves = "position startpos moves";
    for (int i = 0; i < cycles; ++i) {
        moves += " 5i5h 5a5b 5h5i 5b5a";
    }
    return moves;
}

} // namespace

int main() {
    // 指し手が無ければ、履歴は初期局面の1要素だけになる
    {
        const std::vector<Position> history = history_from_usi_position("position startpos");
        assert(history.size() == 1);
        assert(detail::same_position(history.back(), Position::startpos()));
    }

    // 指し手が n 手なら、初期局面を含めて n+1 要素になり、順序が保たれる
    {
        const std::vector<Position> history = history_from_usi_position("position startpos moves 7g7f 3c3d 2g2f");
        assert(history.size() == 4);
        assert(detail::same_position(history[0], Position::startpos()));
        assert(detail::same_position(history[1],
                                     Position::startpos().after_move(*move_from_usi(Position::startpos(), "7g7f"))));
        // 3手指した後は後手番になる（手番の順序も履歴に保たれる）
        assert(history.back().side_to_move() == Color::White);
    }

    // 末尾は現在局面（全指し手を適用した局面）と一致する。手数は比べない
    {
        const std::vector<Position> history = history_from_usi_position(king_shuffle_moves(1));
        assert(history.size() == 5);
        assert(detail::same_position(history.back(), history.front()));
    }

    // 4回目の同一局面は、既存の千日手裁定で Draw として認識される（履歴の順序が正しいこと）
    {
        const std::vector<Position> history = history_from_usi_position(king_shuffle_moves(3));
        assert(history.size() == 13);
        const RepetitionResult result = adjudicate_repetition(history);
        assert(result.status == RepetitionStatus::Draw);
        assert(result.first_occurrence == 0);
        assert(result.fourth_occurrence == 12);
    }

    // 3回目までは千日手ではない
    {
        const std::vector<Position> history = history_from_usi_position(king_shuffle_moves(2));
        const RepetitionResult result = adjudicate_repetition(history);
        assert(result.status == RepetitionStatus::None);
    }

    // sfen 形式でも、初期局面を指定して指し手を適用できる
    {
        const std::string command = "position sfen " + Position::startpos().to_sfen() + " moves 7g7f";
        const std::vector<Position> history = history_from_usi_position(command);
        assert(history.size() == 2);
        assert(detail::same_position(history.front(), Position::startpos()));
    }

    // 合法手でない指し手は拒否する
    {
        bool rejected = false;
        try {
            (void)history_from_usi_position("position startpos moves 5i5a");
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);
    }

    // position で始まらない、または startpos / sfen が無いコマンドは拒否する
    {
        bool rejected = false;
        try {
            (void)history_from_usi_position("go depth 1");
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);

        rejected = false;
        try {
            (void)history_from_usi_position("position moves 7g7f");
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);
    }

    // moves の前に別の語がある場合は拒否する
    {
        bool rejected = false;
        try {
            (void)history_from_usi_position("position startpos 7g7f");
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);
    }

    return 0;
}
