#undef NDEBUG
#include "kadoka/runtime/headless_match.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

class SequenceEngine final : public Engine {
  public:
    explicit SequenceEngine(std::vector<Move> moves) : moves_(std::move(moves)) {}

    [[nodiscard]] std::string name() const override {
        return "sequence-test-engine";
    }

    [[nodiscard]] SearchResult search(const Position&, const SearchLimits&) override {
        ++calls_;
        assert(!moves_.empty());

        const std::size_t selected = index_ < moves_.size() ? index_ : moves_.size() - 1;
        if (index_ < moves_.size()) {
            ++index_;
        }

        SearchResult result;
        result.best_move = moves_[selected];
        result.info = "headless-match-test";
        return result;
    }

    [[nodiscard]] unsigned calls() const noexcept {
        return calls_;
    }

  private:
    std::vector<Move> moves_{};
    std::size_t index_{0};
    unsigned calls_{0};
};

} // namespace

int main() {
    {
        const Position initial = Position::startpos();
        SequenceEngine black({
            Move{Square{7, 7}, Square{7, 5}, PieceType::None, false},
            Move{Square{7, 7}, Square{7, 6}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{3, 3}, Square{3, 4}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_engine_attempts_per_turn = 3;
        limits.max_plies = 2;

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.outcome.reason == GameEndReason::PlyLimit);
        assert(!result.outcome.winner.has_value());
        assert(!result.outcome.loser.has_value());
        assert(!result.stopped_side.has_value());
        assert(result.accepted_moves.size() == 2);
        assert(result.black_illegal_outputs == 1);
        assert(result.white_illegal_outputs == 0);
        assert(black.calls() == 2);
        assert(white.calls() == 1);
        assert(result.final_position.side_to_move() == Color::Black);
        assert(result.final_position.at(Square{7, 6}).type == PieceType::Pawn);
        assert(result.final_position.at(Square{3, 4}).type == PieceType::Pawn);
    }

    {
        const Position initial = Position::startpos();
        const std::string before = initial.to_sfen();
        SequenceEngine black({
            Move{Square{7, 7}, Square{7, 5}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{3, 3}, Square{3, 4}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_engine_attempts_per_turn = 2;
        limits.max_plies = 10;

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
        assert(result.stopped_side == Color::Black);
        assert(!result.outcome.winner.has_value());
        assert(!result.outcome.loser.has_value());
        assert(result.accepted_moves.empty());
        assert(result.black_illegal_outputs == 2);
        assert(result.white_illegal_outputs == 0);
        assert(black.calls() == 2);
        assert(white.calls() == 0);
        assert(result.final_position.to_sfen() == before);
    }

    {
        const Position empty = Position::from_sfen("9/9/9/9/9/9/9/9/9 b - 1");
        SequenceEngine black({
            Move{Square{1, 1}, Square{1, 2}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{1, 1}, Square{1, 2}, PieceType::None, false},
        });

        const MatchResult result = run_headless_match(black, white, empty);

        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.outcome.reason == GameEndReason::NoLegalMoves);
        assert(result.stopped_side == Color::Black);
        assert(!result.outcome.winner.has_value());
        assert(!result.outcome.loser.has_value());
        assert(result.accepted_moves.empty());
        assert(result.black_illegal_outputs == 0);
        assert(result.white_illegal_outputs == 0);
        assert(black.calls() == 0);
        assert(white.calls() == 0);
    }

    {
        const Position mate = Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
        SequenceEngine black({
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
        });

        const MatchResult result = run_headless_match(black, white, mate);

        assert(result.outcome.result == GameResult::WhiteWin);
        assert(result.outcome.reason == GameEndReason::Checkmate);
        assert(result.outcome.winner == Color::White);
        assert(result.outcome.loser == Color::Black);
        assert(!result.stopped_side.has_value());
        assert(result.accepted_moves.empty());
        assert(black.calls() == 0);
        assert(white.calls() == 0);
    }

    {
        const Position initial = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
        SequenceEngine black({
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
            Move{Square{4, 9}, Square{5, 9}, PieceType::None, false},
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
            Move{Square{4, 9}, Square{5, 9}, PieceType::None, false},
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
            Move{Square{4, 9}, Square{5, 9}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 64;

        const MatchResult result = run_headless_match(black, white, initial, limits);
        assert(result.outcome.result == GameResult::ReplayRequired);
        assert(result.outcome.reason == GameEndReason::Repetition);
        assert(!result.outcome.winner.has_value());
        assert(!result.outcome.loser.has_value());
        assert(!result.stopped_side.has_value());
        assert(result.accepted_moves.size() == 12);
    }

    {
        const Position initial = Position::from_sfen("4k4/5R3/9/9/9/9/9/9/K8 b - 1");
        SequenceEngine black({
            Move{Square{4, 2}, Square{5, 2}, PieceType::None, false},
            Move{Square{5, 2}, Square{4, 2}, PieceType::None, false},
            Move{Square{4, 2}, Square{5, 2}, PieceType::None, false},
            Move{Square{5, 2}, Square{4, 2}, PieceType::None, false},
            Move{Square{4, 2}, Square{5, 2}, PieceType::None, false},
            Move{Square{5, 2}, Square{4, 2}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 64;

        const MatchResult result = run_headless_match(black, white, initial, limits);
        assert(result.outcome.result == GameResult::WhiteWin);
        assert(result.outcome.reason == GameEndReason::PerpetualCheckViolation);
        assert(result.outcome.winner == Color::White);
        assert(result.outcome.loser == Color::Black);
        assert(!result.stopped_side.has_value());
        assert(result.accepted_moves.size() == 12);
    }

    {
        // #543: 連続王手の違反が最終 ply で成立した場合、管理上限より先に PerpetualCheckViolation を裁定する。
        const Position initial = Position::from_sfen("4k4/5R3/9/9/9/9/9/9/K8 b - 1");
        SequenceEngine black({
            Move{Square{4, 2}, Square{5, 2}, PieceType::None, false},
            Move{Square{5, 2}, Square{4, 2}, PieceType::None, false},
            Move{Square{4, 2}, Square{5, 2}, PieceType::None, false},
            Move{Square{5, 2}, Square{4, 2}, PieceType::None, false},
            Move{Square{4, 2}, Square{5, 2}, PieceType::None, false},
            Move{Square{5, 2}, Square{4, 2}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 12;

        const MatchResult result = run_headless_match(black, white, initial, limits);
        assert(result.outcome.result == GameResult::WhiteWin);
        assert(result.outcome.reason == GameEndReason::PerpetualCheckViolation);
        assert(result.outcome.winner == Color::White);
        assert(result.outcome.loser == Color::Black);
        assert(!result.stopped_side.has_value());
        assert(result.accepted_moves.size() == 12);
        assert(result.final_position.ply() == 13);
    }

    {
        const Position initial = Position::from_sfen("k8/2G6/GG7/9/9/9/9/9/4K4 b - 1");
        SequenceEngine black({
            Move{Square{9, 3}, Square{9, 2}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 1;

        const MatchResult result = run_headless_match(black, white, initial, limits);
        assert(result.outcome.result == GameResult::BlackWin);
        assert(result.outcome.reason == GameEndReason::Checkmate);
        assert(result.outcome.winner == Color::Black);
        assert(result.outcome.loser == Color::White);
        assert(!result.stopped_side.has_value());
        assert(result.accepted_moves.size() == 1);
        assert(result.accepted_moves[0].from == (Square{9, 3}));
        assert(result.accepted_moves[0].to == (Square{9, 2}));
        assert(result.final_position.at(Square{9, 3}).type == PieceType::None);
        assert(result.final_position.side_to_move() == Color::White);
        // #543: 学習ラベルは決着した GameOutcome と棋譜の手数で作るため、棋譜の手数と局面の手数が一致することを確認する。
        assert(result.final_position.ply() == 2);
        assert(result.outcome.result != GameResult::Unresolved);
        assert(result.final_position.at(Square{9, 2}).type == PieceType::Gold);
        assert(black.calls() == 1);
        assert(white.calls() == 0);
    }

    {
        // #543: 棋譜の回帰。最終 ply の詰みでも、accepted_moves を初期局面から再生すると最終局面と一致し、手数と勝者が学習ラベル用の値と揃う。
        const Position initial = Position::from_sfen("k8/2G6/GG7/9/9/9/9/9/4K4 b - 1");
        SequenceEngine black({
            Move{Square{9, 3}, Square{9, 2}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 1;

        const MatchResult result = run_headless_match(black, white, initial, limits);
        assert(result.outcome.reason == GameEndReason::Checkmate);
        assert(result.outcome.winner == Color::Black);

        Position replayed = initial;
        for (const Move& move : result.accepted_moves) {
            replayed = replayed.after_move(move);
        }
        assert(replayed.to_sfen() == result.final_position.to_sfen());
        assert(replayed.ply() == initial.ply() + static_cast<std::uint32_t>(result.accepted_moves.size()));
        assert(replayed.ply() == 2);
    }

    {
        // #543: 棋譜の回帰。初期詰みでは棋譜が空で、最終局面は初期局面と一致し、手数も変わらない。
        const Position mate = Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
        SequenceEngine black({
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 0;

        const MatchResult result = run_headless_match(black, white, mate, limits);
        assert(result.outcome.reason == GameEndReason::Checkmate);
        assert(result.accepted_moves.empty());
        assert(result.final_position.to_sfen() == mate.to_sfen());
        assert(result.final_position.ply() == mate.ply());
    }

    {
        const Position mate = Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
        SequenceEngine black({
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 0;

        const MatchResult result = run_headless_match(black, white, mate, limits);
        assert(result.outcome.result == GameResult::WhiteWin);
        assert(result.outcome.reason == GameEndReason::Checkmate);
        assert(result.outcome.winner == Color::White);
        assert(result.outcome.loser == Color::Black);
        assert(result.accepted_moves.empty());
        assert(black.calls() == 0);
        assert(white.calls() == 0);
    }

    {
        const Position mate = Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
        SequenceEngine black({
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_engine_attempts_per_turn = 0;

        const MatchResult result = run_headless_match(black, white, mate, limits);
        assert(result.outcome.result == GameResult::WhiteWin);
        assert(result.outcome.reason == GameEndReason::Checkmate);
        assert(!result.stopped_side.has_value());
        assert(black.calls() == 0);
        assert(white.calls() == 0);
    }

    {
        const Position initial = Position::from_sfen("k8/2G6/GG7/9/9/9/9/9/4K4 b - 500");
        SequenceEngine black({
            Move{Square{9, 3}, Square{9, 2}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 1;

        const MatchResult result = run_headless_match(black, white, initial, limits);
        assert(result.outcome.result == GameResult::BlackWin);
        assert(result.outcome.reason == GameEndReason::Checkmate);
        assert(result.accepted_moves.size() == 1);
        assert(result.final_position.ply() == 501);
    }

    {
        const Position initial = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
        SequenceEngine black({
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
            Move{Square{4, 9}, Square{5, 9}, PieceType::None, false},
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
            Move{Square{4, 9}, Square{5, 9}, PieceType::None, false},
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
            Move{Square{4, 9}, Square{5, 9}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 12;

        const MatchResult result = run_headless_match(black, white, initial, limits);
        assert(result.outcome.result == GameResult::ReplayRequired);
        assert(result.outcome.reason == GameEndReason::Repetition);
        assert(result.accepted_moves.size() == 12);
    }

    {
        // #543: 着手直後が詰みではない合法手なしの場合、500手規則より先に NoLegalMoves を裁定する（白玉 9一 は 8一・8二・9二 が金に利かれ、王手ではない）。
        const Position stalemate = Position::from_sfen("k8/2G6/G8/9/9/9/9/9/4K4 b - 500");
        SequenceEngine black({
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 2;

        const MatchResult result = run_headless_match(black, white, stalemate, limits);
        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.outcome.reason == GameEndReason::NoLegalMoves);
        assert(result.stopped_side.has_value());
        assert(*result.stopped_side == Color::White);
        assert(result.accepted_moves.size() == 1);
        assert(result.final_position.ply() == 501);
        assert(black.calls() == 1);
        assert(white.calls() == 0);
    }

    {
        // #543: 初期局面が合法手なしかつ詰みでない場合は、engine を呼ばずに未解決の NoLegalMoves にする。
        const Position stalemate = Position::from_sfen("k8/2G6/G8/9/9/9/9/9/4K4 w - 1");
        SequenceEngine black({
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 0;
        limits.max_engine_attempts_per_turn = 0;

        const MatchResult result = run_headless_match(black, white, stalemate, limits);
        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.outcome.reason == GameEndReason::NoLegalMoves);
        assert(result.stopped_side.has_value());
        assert(*result.stopped_side == Color::White);
        assert(result.accepted_moves.empty());
        assert(black.calls() == 0);
        assert(white.calls() == 0);
    }

    return 0;
}
