#undef NDEBUG
#include "kadoka/judge.hpp"
#include "kadoka/movegen.hpp"

#include <cassert>
#include <set>
#include <stdexcept>

using namespace kadoka::shogi;

namespace {

// { "責務": "王の1マス移動の着手を作る", "引数": { "ff": "移動元の筋", "fr": "移動元の段", "tf": "移動先の筋", "tr": "移動先の段" }, "戻り値": "Move" }
Move step(int ff, int fr, int tf, int tr) {
    return Move{Square{static_cast<std::uint8_t>(ff), static_cast<std::uint8_t>(fr)},
                Square{static_cast<std::uint8_t>(tf), static_cast<std::uint8_t>(tr)}, PieceType::None, false};
}

} // namespace

int main() {
    // 初期局面の合法手数と適用・取り消しの往復
    {
        GameJudge game;
        const std::string before = game.current().to_sfen();
        const auto moves = game.legal_moves();
        assert(moves.size() == 30);
        for (const Move& move : moves) {
            game.apply(move);
            assert(game.current().side_to_move() == Color::White);
            assert(game.unmake());
            assert(game.current().to_sfen() == before);
        }
        assert(!game.unmake());
        Position position = Position::startpos();
        const UndoRecord record = apply_legal_move(position, moves.front());
        unmake_move(position, record);
        assert(position.to_sfen() == before);
    }
    // 非合法手の拒否
    {
        GameJudge game;
        bool thrown = false;
        try {
            game.apply(step(7, 7, 7, 5));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);
    }
    // 局面IDは手数を無視し、局面が違えば変わる
    {
        const Position a = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
        const Position b = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 77");
        const Position c = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w - 1");
        assert(position_id(a) == position_id(b));
        assert(position_key(a) == position_key(b));
        assert(position_id(a) != position_id(c));
        std::set<std::uint64_t> ids;
        for (const Move& move : generate_legal_moves(Position::startpos())) {
            ids.insert(position_id(Position::startpos().after_move(move)));
        }
        assert(ids.size() == 30);
    }
    // 詰み
    {
        GameJudge game{Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1")};
        const JudgeResult result = game.judge();
        assert(result.status == JudgeStatus::Checkmate);
        assert(result.winner == Color::White);
    }
    // 合法手なし
    {
        GameJudge game{Position::from_sfen("9/9/9/9/9/9/9/9/9 b - 1")};
        assert(game.judge().status == JudgeStatus::NoLegalMoves);
    }
    // 千日手と取り消し後の復帰
    {
        GameJudge game{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};
        for (int i = 0; i < 3; ++i) {
            game.apply(step(5, 9, 4, 9));
            game.apply(step(5, 1, 4, 1));
            game.apply(step(4, 9, 5, 9));
            assert(game.judge().status == JudgeStatus::Ongoing || i == 2);
            game.apply(step(4, 1, 5, 1));
        }
        assert(game.judge().status == JudgeStatus::RepetitionDraw);
        assert(game.unmake());
        assert(game.judge().status == JudgeStatus::Ongoing);
    }
    // 投了
    {
        GameJudge game;
        game.resign(Color::Black);
        const JudgeResult result = game.judge();
        assert(result.status == JudgeStatus::Resignation);
        assert(result.winner == Color::White);
    }
    // 500手持将棋
    {
        GameJudge game{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 500")};
        game.apply(step(5, 9, 4, 9));
        assert(game.judge().status == JudgeStatus::ImpasseReplay);
    }
    // 入玉宣言: 王が敵陣にいない宣言は宣言側の負け
    {
        GameJudge game;
        game.declare_entering_king(Color::Black);
        assert(game.judge().status == JudgeStatus::DeclarationLoss);
        assert(game.judge().winner == Color::White);
    }
    return 0;
}
