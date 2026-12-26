#undef NDEBUG
#include "kadoka/runtime/headless_match.hpp"

#include <cassert>
#include <cstddef>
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
        assert(result.final_position.at(Square{9, 2}).type == PieceType::Gold);
        assert(black.calls() == 1);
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
        // 最終 ply（max_plies = 12）で連続王手の千日手が成立した場合は、PlyLimit ではなく敗北になる。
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
        // 棋譜: 受理された 12 手がそのまま残る。学習ラベル: PerpetualCheckViolation の勝敗。
        assert(result.outcome.result == GameResult::WhiteWin);
        assert(result.outcome.reason == GameEndReason::PerpetualCheckViolation);
        assert(result.outcome.winner == Color::White);
        assert(result.outcome.loser == Color::Black);
        assert(!result.stopped_side.has_value());
        assert(result.accepted_moves.size() == 12);
        assert(result.final_position.ply() == 13);
        assert(black.calls() == 6);
        assert(white.calls() == 6);
    }

    {
        // 初期局面が 501 手目の場合は、engine を呼ばずに 500手規則で未解決の再試行扱いになる（PlyLimit にはならない）。
        const Position initial = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 501");
        SequenceEngine black({
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 0;
        limits.max_engine_attempts_per_turn = 0;

        const MatchResult result = run_headless_match(black, white, initial, limits);
        assert(result.outcome.result == GameResult::ReplayRequired);
        assert(result.outcome.reason == GameEndReason::Impasse);
        assert(!result.outcome.winner.has_value());
        assert(!result.outcome.loser.has_value());
        assert(!result.stopped_side.has_value());
        assert(result.accepted_moves.empty());
        assert(black.calls() == 0);
        assert(white.calls() == 0);
    }

    {
        // 最終許容 ply（max_plies = 1）で 500手規則が成立した場合は、PlyLimit ではなく Impasse になる。
        const Position initial = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 500");
        SequenceEngine black({
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = 1;

        const MatchResult result = run_headless_match(black, white, initial, limits);
        // 棋譜: 受理された 1 手。学習ラベル: Impasse（ReplayRequired）で勝敗は付かない。
        assert(result.outcome.result == GameResult::ReplayRequired);
        assert(result.outcome.reason == GameEndReason::Impasse);
        assert(!result.outcome.winner.has_value());
        assert(!result.outcome.loser.has_value());
        assert(!result.stopped_side.has_value());
        assert(result.accepted_moves.size() == 1);
        assert(result.final_position.ply() == 501);
        assert(black.calls() == 1);
        assert(white.calls() == 0);
    }

    return 0;
}
