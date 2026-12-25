#undef NDEBUG
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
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

class WalkEngine final : public Engine {
  public:
    // 合法手を決定的な乱数で選び、own_calls 回目の探索で投了する
    WalkEngine(std::uint64_t seed, unsigned resign_at_call) : state_(seed), resign_at_call_(resign_at_call) {}

    [[nodiscard]] std::string name() const override {
        return "walk-test-engine";
    }

    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits&) override {
        const unsigned call = calls_++;
        SearchResult result;
        result.info = "headless-match-walk-test";
        if (call == resign_at_call_) {
            result.action = EngineAction::Resign;
            return result;
        }
        // 相手に合法手が残る手だけを選び、詰みによる早期終局を避ける
        std::vector<Move> candidates;
        for (const Move& move : generate_legal_moves(position)) {
            if (!generate_legal_moves(position.after_move(move)).empty()) {
                candidates.push_back(move);
            }
        }
        assert(!candidates.empty());
        state_ = state_ * 6364136223846793005ULL + 1442695040888963407ULL;
        result.best_move = candidates[static_cast<std::size_t>((state_ >> 33) % candidates.size())];
        return result;
    }

    [[nodiscard]] unsigned calls() const noexcept {
        return calls_;
    }

  private:
    std::uint64_t state_;
    unsigned resign_at_call_;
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

    // 手数上限を無制限にすると、512手を超えても PlyLimit で止まらない（500手規則は無効）
    {
        const Position initial = Position::startpos();
        WalkEngine black(1, 300);
        WalkEngine white(2, 300);

        MatchLimits limits;
        limits.max_plies = std::nullopt;
        limits.automatic_impasse_rule = AutomaticImpasseRule::Disabled;

        const MatchResult result = run_headless_match(black, white, initial, limits);
        assert(result.accepted_moves.size() == 600);
        assert(result.outcome.result == GameResult::WhiteWin);
        assert(result.outcome.reason == GameEndReason::Resignation);
        assert(!result.stopped_side.has_value());
    }

    // 不正手が4回以上続いても、試行回数を無制限にすれば次の合法手まで進む
    {
        const Position initial = Position::startpos();
        SequenceEngine black({
            Move{Square{7, 7}, Square{7, 5}, PieceType::None, false},
            Move{Square{7, 7}, Square{7, 5}, PieceType::None, false},
            Move{Square{7, 7}, Square{7, 5}, PieceType::None, false},
            Move{Square{7, 7}, Square{7, 5}, PieceType::None, false},
            Move{Square{7, 7}, Square{7, 6}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{3, 3}, Square{3, 4}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_engine_attempts_per_turn = std::nullopt;
        limits.max_plies = 2;

        const MatchResult result = run_headless_match(black, white, initial, limits);
        assert(result.outcome.reason == GameEndReason::PlyLimit);
        assert(result.accepted_moves.size() == 2);
        assert(result.black_illegal_outputs == 4);
        assert(black.calls() == 5);
    }

    // 有限の境界値: 手数0は即座に PlyLimit、手数1は1手で PlyLimit、試行0は即座に EngineAttemptLimit
    {
        const Position initial = Position::startpos();
        SequenceEngine black({
            Move{Square{7, 7}, Square{7, 6}, PieceType::None, false},
        });
        SequenceEngine white({
            Move{Square{3, 3}, Square{3, 4}, PieceType::None, false},
        });

        MatchLimits zero_plies;
        zero_plies.max_plies = 0;
        const MatchResult zero = run_headless_match(black, white, initial, zero_plies);
        assert(zero.outcome.reason == GameEndReason::PlyLimit);
        assert(zero.accepted_moves.empty());
        assert(black.calls() == 0);

        MatchLimits one_ply;
        one_ply.max_plies = 1;
        const MatchResult one = run_headless_match(black, white, initial, one_ply);
        assert(one.outcome.reason == GameEndReason::PlyLimit);
        assert(one.accepted_moves.size() == 1);

        MatchLimits zero_attempts;
        zero_attempts.max_engine_attempts_per_turn = 0;
        const MatchResult attempts = run_headless_match(black, white, initial, zero_attempts);
        assert(attempts.outcome.reason == GameEndReason::EngineAttemptLimit);
        assert(attempts.stopped_side == Color::Black);
        assert(attempts.accepted_moves.empty());
    }

    return 0;
}
