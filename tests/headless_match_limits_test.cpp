#undef NDEBUG
#include "kadoka/runtime/headless_match.hpp"

#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>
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

/* {
  "責務": {"SleepingEngine": "探索に指定時間を使ってから合法手を返すテスト用の Engine（実行時間の上限テスト用）"},
  "フィールド": {
    "delay_": "1回の search で待つ時間",
    "calls_": "search が呼ばれた回数"
  },
  "補足": ["管理上の実行時間（壁時計）の超過を、手番の後で確かめる経路の検証に使う"]
} */
class SleepingEngine final : public Engine {
  public:
    explicit SleepingEngine(std::chrono::milliseconds delay) : delay_(delay) {}

    [[nodiscard]] std::string name() const override {
        return "sleeping-limits-test-engine";
    }

    [[nodiscard]] SearchResult search(const Position&, const SearchLimits&) override {
        ++calls_;
        std::this_thread::sleep_for(delay_);

        SearchResult result;
        // 先手の歩を 7七 から 7六 へ進める合法手。
        result.best_move = Move{Square{7, 7}, Square{7, 6}, PieceType::None, false};
        result.info = "headless-match-limits-test";
        return result;
    }

    [[nodiscard]] unsigned calls() const noexcept {
        return calls_;
    }

  private:
    std::chrono::milliseconds delay_{};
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
        // 停止要求が出る時点と同じ着手で千日手が成立した時は、Cancelled より千日手を優先する（#543）。
        // 白の6回目の探索の後（12手目、同一局面の4回目の出現）にだけ停止要求が真になる。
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
        limits.cancel_requested = [&white] { return white.calls() >= 6; };

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.accepted_moves.size() == 12);
        assert(result.outcome.result == GameResult::ReplayRequired);
        assert(result.outcome.reason == GameEndReason::Repetition);
        assert(!result.stopped_side.has_value());
    }

    {
        // 正式終局の無い合法手は、停止要求が出ると確定せず破棄される。停止したのはその手番の側。
        const Position initial = Position::startpos();
        ScriptedEngine black({legal_black_pawn()});
        ScriptedEngine white({legal_white_pawn()});

        MatchLimits limits;
        limits.max_plies = std::nullopt;
        limits.max_engine_attempts_per_turn = std::nullopt;
        limits.cancel_requested = [&black] { return black.calls() >= 1; };

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.outcome.reason == GameEndReason::Cancelled);
        assert(result.accepted_moves.empty());
        assert(result.stopped_side == Color::Black);
        assert(white.calls() == 0);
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

    {
        // 既定値は従来どおり 512 手と再試行 3 回。不正手を出し続ける先手は 3 回で止まる。
        const MatchLimits defaults;
        assert(defaults.max_plies == std::optional<std::uint32_t>{512});
        assert(defaults.max_engine_attempts_per_turn == std::optional<std::uint32_t>{3});
        assert(defaults.automatic_impasse_rule == AutomaticImpasseRule::Jsa500Moves);

        const Position initial = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
        ScriptedEngine black({Move{Square{5, 9}, Square{5, 5}, PieceType::None, false}});
        ScriptedEngine white({legal_white_pawn()});

        const MatchResult result = run_headless_match(black, white, initial, defaults);

        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
        assert(result.stopped_side == Color::Black);
        assert(result.black_illegal_outputs == 3);
        assert(black.calls() == 3);
        assert(white.calls() == 0);
        assert(result.accepted_moves.empty());
    }

    {
        // 500 手規則は手数上限と独立。手数無制限でも、規則が有効なら 501 手目で持将棋になる。
        const Position initial = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 500");
        ScriptedEngine black({Move{Square{5, 9}, Square{4, 9}, PieceType::None, false}});
        ScriptedEngine white({Move{Square{5, 1}, Square{4, 1}, PieceType::None, false}});

        MatchLimits limits;
        limits.max_plies = std::nullopt;
        limits.max_engine_attempts_per_turn = std::nullopt;

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.reason == GameEndReason::Impasse);
        assert(result.outcome.result == GameResult::ReplayRequired);
        assert(result.accepted_moves.size() == 1);
        assert(black.calls() == 1);
        assert(white.calls() == 0);
    }

    {
        // 500 手規則を無効にし、手数を無制限にすると、501 手目以降も対局は続く（上限 2 手で止まる）。
        const Position initial = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 500");
        ScriptedEngine black({Move{Square{5, 9}, Square{4, 9}, PieceType::None, false}});
        ScriptedEngine white({Move{Square{5, 1}, Square{4, 1}, PieceType::None, false}});

        MatchLimits limits;
        limits.max_plies = 2;
        limits.automatic_impasse_rule = AutomaticImpasseRule::Disabled;

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.reason == GameEndReason::PlyLimit);
        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.accepted_moves.size() == 2);
        assert(result.final_position.ply() == 502);
        assert(black.calls() == 1);
        assert(white.calls() == 1);
    }

    {
        // 実効上限の記録。無制限は文字列 unlimited、0 は 0、停止要求は記録に含めない。
        MatchLimits defaults;
        const std::string default_text = describe_match_limits(defaults);
        assert(default_text == "{\"schema\":\"match_limits.v1\",\"max_engine_attempts_per_turn\":3,"
                               "\"max_plies\":512,\"admin_time_limit_ms\":\"unlimited\","
                               "\"automatic_impasse_rule\":\"jsa_500_moves\","
                               "\"mutual_impasse_enabled\":true,\"mutual_impasse_policy\":\"jsa_24_point\"}");

        MatchLimits zero;
        zero.max_plies = 0;
        zero.max_engine_attempts_per_turn = 0;
        assert(describe_match_limits(zero).find("\"max_plies\":0,") != std::string::npos);
        assert(describe_match_limits(zero).find("\"max_engine_attempts_per_turn\":0,") != std::string::npos);

        MatchLimits unlimited;
        unlimited.max_plies = std::nullopt;
        unlimited.max_engine_attempts_per_turn = std::nullopt;
        assert(describe_match_limits(unlimited).find("\"max_plies\":\"unlimited\"") != std::string::npos);
        assert(describe_match_limits(unlimited) != describe_match_limits(zero));

        MatchLimits cancellable = defaults;
        cancellable.cancel_requested = [] { return true; };
        assert(describe_match_limits(cancellable) == default_text);

        MatchLimits rule_off = defaults;
        rule_off.automatic_impasse_rule = AutomaticImpasseRule::Disabled;
        assert(describe_match_limits(rule_off).find("\"automatic_impasse_rule\":\"disabled\"") != std::string::npos);
    }

    {
        // 識別子は同じ実効値なら同じ、違う実効値なら違う。形式は fnv1a64: と 16 桁の 16 進数。
        const MatchLimits defaults;
        const std::string hash = match_limits_hash(defaults);
        assert(hash.size() == 8 + 16);
        assert(hash.rfind("fnv1a64:", 0) == 0);
        assert(hash == match_limits_hash(MatchLimits{}));

        MatchLimits unlimited = defaults;
        unlimited.max_plies = std::nullopt;
        assert(match_limits_hash(unlimited) != hash);

        MatchLimits rule_off = defaults;
        rule_off.automatic_impasse_rule = AutomaticImpasseRule::Disabled;
        assert(match_limits_hash(rule_off) != hash);
    }

    {
        // 管理上の実行時間 0 は、手番を始める前に Cancelled で止まる（探索は呼ばれない）。
        const Position initial = Position::startpos();
        ScriptedEngine black({legal_black_pawn()});
        ScriptedEngine white({legal_white_pawn()});

        MatchLimits limits;
        limits.admin_time_limit = std::chrono::milliseconds{0};

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.outcome.reason == GameEndReason::Cancelled);
        assert(!result.outcome.winner.has_value());
        assert(!result.outcome.loser.has_value());
        assert(result.stopped_side == Color::Black);
        assert(result.accepted_moves.empty());
        assert(black.calls() == 0);
        assert(white.calls() == 0);
        assert(describe_match_limits(limits).find("\"admin_time_limit_ms\":0,") != std::string::npos);
    }

    {
        // 管理上の実行時間の超過は、手番の後で確かめる。超過した手番の合法手は確定しない。
        // 探索が50ms、上限が20msなので、1回目の探索の後で必ず Cancelled になる。
        const Position initial = Position::startpos();
        SleepingEngine black(std::chrono::milliseconds{50});
        ScriptedEngine white({legal_white_pawn()});

        MatchLimits limits;
        limits.admin_time_limit = std::chrono::milliseconds{20};

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.result == GameResult::Unresolved);
        assert(result.outcome.reason == GameEndReason::Cancelled);
        assert(result.stopped_side == Color::Black);
        assert(result.accepted_moves.empty());
        assert(black.calls() == 1);
        assert(white.calls() == 0);
    }

    {
        // 管理上の実行時間を十分に長くすると、既存の手数上限で止まる（時間上限は手数を変えない）。
        const Position initial = Position::startpos();
        ScriptedEngine black({legal_black_pawn()});
        ScriptedEngine white({legal_white_pawn()});

        MatchLimits limits;
        limits.max_plies = 2;
        limits.admin_time_limit = std::chrono::hours{1};

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.reason == GameEndReason::PlyLimit);
        assert(result.accepted_moves.size() == 2);
        assert(!result.stopped_side.has_value());
    }

    {
        // 停止要求（cancel_requested）と実行時間の両方が無い時は、cancel_requested の呼び出し回数を変えない。
        const Position initial = Position::startpos();
        ScriptedEngine black({legal_black_pawn()});
        ScriptedEngine white({legal_white_pawn()});

        unsigned cancel_calls = 0;
        MatchLimits limits;
        limits.max_plies = 2;
        limits.cancel_requested = [&cancel_calls] {
            ++cancel_calls;
            return false;
        };

        const MatchResult result = run_headless_match(black, white, initial, limits);

        assert(result.outcome.reason == GameEndReason::PlyLimit);
        assert(cancel_calls == 2);
    }

    return 0;
}
