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

/* {
  "責務": {"ScriptedEngine": "事前に与えた手を順に返す（最後の手は以後繰り返す）テスト用の Engine"},
  "フィールド": {
    "moves_": "返す手の列",
    "index_": "次に返す手の位置",
    "calls_": "search が呼ばれた回数"
  },
  "補足": ["公式の時計や局面の判定は run_headless_match 側で行う"]
} */
class ScriptedEngine final : public Engine {
  public:
    explicit ScriptedEngine(std::vector<Move> moves) : moves_(std::move(moves)) {}

    [[nodiscard]] std::string name() const override {
        return "scripted-limits-test-engine";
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
        result.info = "headless-match-limits-test";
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

/* {
  "責務": {"CyclingEngine": "与えた手を順番に循環して返すテスト用の Engine"},
  "フィールド": {
    "moves_": "循環させる手の列",
    "calls_": "search が呼ばれた回数"
  },
  "補足": ["千日手のように同じ手順を繰り返す対局に使う"]
} */
class CyclingEngine final : public Engine {
  public:
    explicit CyclingEngine(std::vector<Move> moves) : moves_(std::move(moves)) {}

    [[nodiscard]] std::string name() const override {
        return "cycling-limits-test-engine";
    }

    [[nodiscard]] SearchResult search(const Position&, const SearchLimits&) override {
        const std::size_t selected = calls_ % moves_.size();
        ++calls_;

        SearchResult result;
        result.best_move = moves_[selected];
        result.info = "headless-match-limits-test";
        return result;
    }

    [[nodiscard]] unsigned calls() const noexcept {
        return calls_;
    }

  private:
    std::vector<Move> moves_{};
    unsigned calls_{0};
};

// 先手の歩を 7七 から 7六 へ進める合法手。
Move legal_black_pawn() {
    return Move{Square{7, 7}, Square{7, 6}, PieceType::None, false};
}

// 先手の歩を 7七 から 7五 へ進める不正手（歩の二マス前進）。
Move illegal_black_pawn() {
    return Move{Square{7, 7}, Square{7, 5}, PieceType::None, false};
}

// 後手の歩を 3三 から 3四 へ進める合法手。
Move legal_white_pawn() {
    return Move{Square{3, 3}, Square{3, 4}, PieceType::None, false};
}

} // namespace

int main() {
    {
        // 無制限の再試行でも、不正着手は履歴に入らず、手数上限まで対局が進む。
        const Position initial = Position::startpos();
        ScriptedEngine black({
            illegal_black_pawn(),
            illegal_black_pawn(),
            illegal_black_pawn(),
            illegal_black_pawn(),
            illegal_black_pawn(),
            legal_black_pawn(),
        });
        ScriptedEngine white({legal_white_pawn()});

        MatchLimits limits;
        limits.max_engine_attempts_per_turn = std::nullopt;
        limits.max_plies = 1;

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.outcome.reason == GameEndReason::PlyLimit);
        assert(result.accepted_moves.size() == 1);
        assert(result.black_illegal_outputs == 5);
        assert(result.white_illegal_outputs == 0);
        assert(black.calls() == 6);
        assert(white.calls() == 0);
        assert(!result.stopped_side.has_value());
    }

    {
        // 有限の再試行上限 1 では、不正着手を再試行せず停止する（既存の挙動を維持する）。
        const Position initial = Position::startpos();
        ScriptedEngine black({illegal_black_pawn(), legal_black_pawn()});
        ScriptedEngine white({legal_white_pawn()});

        MatchLimits limits;
        limits.max_engine_attempts_per_turn = 1;
        limits.max_plies = 10;

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
        assert(result.stopped_side == Color::Black);
        assert(result.accepted_moves.empty());
        assert(result.black_illegal_outputs == 1);
        assert(black.calls() == 1);
        assert(white.calls() == 0);
    }

    {
        // 再試行上限 0 は無制限ではなく、直ちに停止する（既存の 0 の意味を維持する）。
        const Position initial = Position::startpos();
        ScriptedEngine black({legal_black_pawn()});
        ScriptedEngine white({legal_white_pawn()});

        MatchLimits limits;
        limits.max_engine_attempts_per_turn = 0;
        limits.max_plies = 10;

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.accepted_moves.empty());
        assert(black.calls() == 0);
    }

    {
        // 手数上限 0 は無制限ではなく、対局を開始せず PlyLimit で止まる。
        const Position initial = Position::startpos();
        ScriptedEngine black({legal_black_pawn()});
        ScriptedEngine white({legal_white_pawn()});

        MatchLimits limits;
        limits.max_plies = 0;

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.reason == GameEndReason::PlyLimit);
        assert(result.accepted_moves.empty());
        assert(black.calls() == 0);
        assert(white.calls() == 0);
    }

    {
        // 手数上限 1 は、先手の 1 手だけを確定して PlyLimit で止まる。
        const Position initial = Position::startpos();
        ScriptedEngine black({legal_black_pawn()});
        ScriptedEngine white({legal_white_pawn()});

        MatchLimits limits;
        limits.max_plies = 1;

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.reason == GameEndReason::PlyLimit);
        assert(result.accepted_moves.size() == 1);
        assert(black.calls() == 1);
        assert(white.calls() == 0);
    }

    {
        // 無制限の手数でも、千日手は従来どおり検出される（手数上限は千日手判定を妨げない）。
        const Position initial = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
        CyclingEngine black({
            Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
            Move{Square{4, 9}, Square{5, 9}, PieceType::None, false},
        });
        CyclingEngine white({
            Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
            Move{Square{4, 1}, Square{5, 1}, PieceType::None, false},
        });

        MatchLimits limits;
        limits.max_plies = std::nullopt;
        limits.max_engine_attempts_per_turn = std::nullopt;

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.result == GameResult::ReplayRequired);
        assert(result.outcome.reason == GameEndReason::Repetition);
        assert(!result.stopped_side.has_value());
    }

    {
        // 無制限の再試行は、停止要求が出た時点で Unresolved（Cancelled）として止まる。
        const Position initial = Position::startpos();
        ScriptedEngine black({illegal_black_pawn()});
        ScriptedEngine white({legal_white_pawn()});

        MatchLimits limits;
        limits.max_engine_attempts_per_turn = std::nullopt;
        limits.max_plies = std::nullopt;
        limits.cancel_requested = [&black] { return black.calls() >= 3; };

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.outcome.reason == GameEndReason::Cancelled);
        assert(!result.outcome.winner.has_value());
        assert(!result.outcome.loser.has_value());
        assert(result.stopped_side == Color::Black);
        assert(result.accepted_moves.empty());
        assert(result.black_illegal_outputs == 3);
        assert(black.calls() == 3);
        assert(white.calls() == 0);
    }

    {
        // 停止要求が常に真でも、正式な詰みは Cancelled より優先して判定される。
        const Position mate = Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
        ScriptedEngine black({legal_black_pawn()});
        ScriptedEngine white({legal_white_pawn()});

        MatchLimits limits;
        limits.cancel_requested = [] { return true; };

        const MatchResult result = run_headless_match(black, white, mate, limits);

        assert(result.outcome.result == GameResult::WhiteWin);
        assert(result.outcome.reason == GameEndReason::Checkmate);
        assert(!result.stopped_side.has_value());
        assert(black.calls() == 0);
    }

    {
        // 停止要求が無い（空の関数）時は、通常どおり手数上限で止まる。
        const Position initial = Position::startpos();
        ScriptedEngine black({legal_black_pawn()});
        ScriptedEngine white({legal_white_pawn()});

        MatchLimits limits;
        limits.max_plies = 2;

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.reason == GameEndReason::PlyLimit);
        assert(result.accepted_moves.size() == 2);
        assert(!result.stopped_side.has_value());
    }

    return 0;
}
