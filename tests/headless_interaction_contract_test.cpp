#undef NDEBUG
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/runtime/interaction_contract.hpp"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <thread>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

// 着手の決定で Engine がとる振る舞い
enum class SearchPlan : std::uint8_t {
    Offer,
    OfferThenMove,
    Move,
    Throw,
    DeadlineError,
    ThrowNonStandard,
};

// 合意応答で Engine が起こす障害
enum class ResponseFault : std::uint8_t {
    None,
    Throw,
    DeadlineError,
    ThrowNonStandard,
};

/*
{
  "責務": "std::exception を継承しない例外を表す試験用の型",
  "処理": "Engine がこの型を投げたとき、Runtime は catch (...) で受けて対局の外へ出さないことを確かめる",
  "補足": "#544 の試験用。std::exception 系の catch では捕捉されない"
}
*/
struct NonStandardFailure {};

/*
{
  "責務": "期限・中断の契約を試験するための scripted Engine",
  "処理": "search と respond_to_mutual_impasse_offer の振る舞いを設定で切り替え、呼び出し回数を数える",
  "補足": "ネイティブ engine は協調中断を持たないため、期限超過は応答の計測で判定される。sleep は期限との競合を作るためだけに使う"
}
*/
class ScriptedEngine final : public Engine {
  public:
    ScriptedEngine(SearchPlan plan, Move move) : plan_(plan), move_(move) {}

    [[nodiscard]] std::string name() const override {
        return "scripted-interaction-test-engine";
    }

    [[nodiscard]] SearchResult search(const Position&, const SearchLimits&) override {
        ++searches_;
        SearchResult result;
        switch (plan_) {
        case SearchPlan::Offer:
            result.action = EngineAction::OfferMutualImpasse;
            return result;
        case SearchPlan::OfferThenMove:
            if (searches_ == 1) {
                result.action = EngineAction::OfferMutualImpasse;
                return result;
            }
            result.best_move = move_;
            return result;
        case SearchPlan::Move:
            result.best_move = move_;
            return result;
        case SearchPlan::Throw:
            throw std::runtime_error("scripted search failure");
        case SearchPlan::DeadlineError:
            throw InteractionDeadlineError("scripted search deadline");
        case SearchPlan::ThrowNonStandard:
            throw NonStandardFailure{};
        }
        return result;
    }

    [[nodiscard]] MutualImpasseResponse respond_to_mutual_impasse_offer(const Position&) override {
        ++responses_;
        if (response_delay_ > std::chrono::milliseconds::zero()) {
            std::this_thread::sleep_for(response_delay_);
        }
        switch (fault_) {
        case ResponseFault::Throw:
            throw std::runtime_error("scripted response failure");
        case ResponseFault::DeadlineError:
            throw InteractionDeadlineError("scripted response deadline");
        case ResponseFault::ThrowNonStandard:
            throw NonStandardFailure{};
        case ResponseFault::None:
            break;
        }
        return response_;
    }

    void set_response(MutualImpasseResponse response) noexcept {
        response_ = response;
    }
    void set_response_fault(ResponseFault fault) noexcept {
        fault_ = fault;
    }
    void set_response_delay(std::chrono::milliseconds delay) noexcept {
        response_delay_ = delay;
    }

    [[nodiscard]] unsigned searches() const noexcept {
        return searches_;
    }
    [[nodiscard]] unsigned responses() const noexcept {
        return responses_;
    }

  private:
    SearchPlan plan_;
    Move move_;
    MutualImpasseResponse response_{MutualImpasseResponse::Decline};
    ResponseFault fault_{ResponseFault::None};
    std::chrono::milliseconds response_delay_{0};
    unsigned searches_{0};
    unsigned responses_{0};
};

// 黒玉が敵陣にあるため、相互持将棋の合意条件を満たす局面
Position agreement_position() {
    return Position::from_sfen("4K4/9/9/9/9/9/9/9/4k4 b - 1");
}

Move black_king_step() {
    return Move{Square{5, 1}, Square{4, 1}, PieceType::None, false};
}

// 合意条件を満たさない初期局面の 7七歩（7七→7六）
Move startpos_pawn_push() {
    return Move{Square{7, 7}, Square{7, 6}, PieceType::None, false};
}

void test_contract_helpers() {
    using std::chrono::nanoseconds;

    assert(deadline_reached(nanoseconds{0}, nanoseconds{0}));
    assert(deadline_reached(nanoseconds{5}, nanoseconds{5}));
    assert(!deadline_reached(nanoseconds{4}, nanoseconds{5}));

    assert(effective_agreement_response(InteractionStopReason::Responded, MutualImpasseResponse::Accept) ==
           MutualImpasseResponse::Accept);
    assert(effective_agreement_response(InteractionStopReason::Responded, MutualImpasseResponse::Decline) ==
           MutualImpasseResponse::Decline);
    assert(effective_agreement_response(InteractionStopReason::DeadlineExceeded, MutualImpasseResponse::Accept) ==
           MutualImpasseResponse::Decline);
    assert(effective_agreement_response(InteractionStopReason::BackendFailed, MutualImpasseResponse::Accept) ==
           MutualImpasseResponse::Decline);

    assert(std::strcmp(interaction_kind_name(InteractionKind::MoveDecision), "move_decision") == 0);
    assert(std::strcmp(interaction_kind_name(InteractionKind::MutualImpasseAgreement), "mutual_impasse_agreement") ==
           0);
    assert(std::strcmp(interaction_stop_reason_name(InteractionStopReason::Responded), "responded") == 0);
    assert(std::strcmp(interaction_stop_reason_name(InteractionStopReason::DeadlineExceeded), "deadline_exceeded") ==
           0);
    assert(std::strcmp(interaction_stop_reason_name(InteractionStopReason::BackendFailed), "backend_failed") == 0);
}

// 合意応答が期限内に Accept を返した場合、持将棋の裁定に進む
void test_agreement_accepted_in_time() {
    ScriptedEngine black{SearchPlan::Offer, black_king_step()};
    ScriptedEngine white{SearchPlan::Move, black_king_step()};
    white.set_response(MutualImpasseResponse::Accept);

    MatchLimits limits;
    limits.max_plies = 4;
    limits.mutual_impasse_response_limit = std::chrono::milliseconds(60000);
    const MatchResult result = run_headless_match(black, white, agreement_position(), limits);

    assert(result.outcome.reason == GameEndReason::Impasse);
    assert(result.last_interaction_stop == InteractionStopReason::Responded);
    assert(white.responses() == 1);
    assert(black.searches() == 1);
}

// 期限に達した Accept は採用しない（期限と応答の競合は期限超過側に倒す）
void test_late_accept_is_discarded() {
    ScriptedEngine black{SearchPlan::Offer, black_king_step()};
    ScriptedEngine white{SearchPlan::Move, black_king_step()};
    white.set_response(MutualImpasseResponse::Accept);

    MatchLimits limits;
    limits.max_plies = 4;
    limits.max_engine_attempts_per_turn = 2;
    limits.mutual_impasse_response_limit = std::chrono::milliseconds(0); // #544 試験用の期限
    const MatchResult result = run_headless_match(black, white, agreement_position(), limits);

    assert(result.outcome.result == GameResult::Unresolved);
    assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
    assert(result.stopped_side.has_value() && *result.stopped_side == Color::Black);
    assert(result.last_interaction_stop == InteractionStopReason::DeadlineExceeded);
    assert(white.responses() == 2);
    assert(black.searches() == 2);
}

// 遅延した合意応答の時間は相手の時計に課金され、時間切れなら申し出た側が勝つ
void test_late_response_charges_responder_clock() {
    ScriptedEngine black{SearchPlan::Offer, black_king_step()};
    ScriptedEngine white{SearchPlan::Move, black_king_step()};
    white.set_response(MutualImpasseResponse::Accept);
    white.set_response_delay(std::chrono::milliseconds(2));

    MatchLimits limits;
    limits.max_plies = 4;
    limits.white_time_control = PlayerTimeControl{std::chrono::milliseconds(0), std::chrono::milliseconds(0)};
    const MatchResult result = run_headless_match(black, white, agreement_position(), limits);

    assert(result.outcome.result == GameResult::BlackWin);
    assert(result.outcome.reason == GameEndReason::TimeForfeit);
    assert(result.outcome.winner.has_value() && *result.outcome.winner == Color::Black);
    assert(white.responses() == 1);
}

// 合意応答の例外は対局の外へ出さず、Decline として試行回数を消費する
void test_agreement_exception_is_isolated() {
    ScriptedEngine black{SearchPlan::Offer, black_king_step()};
    ScriptedEngine white{SearchPlan::Move, black_king_step()};
    white.set_response(MutualImpasseResponse::Accept);
    white.set_response_fault(ResponseFault::Throw);

    MatchLimits limits;
    limits.max_plies = 4;
    const MatchResult result = run_headless_match(black, white, agreement_position(), limits);

    assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
    assert(result.last_interaction_stop == InteractionStopReason::BackendFailed);
    assert(white.responses() == limits.max_engine_attempts_per_turn);
    assert(black.searches() == limits.max_engine_attempts_per_turn);
}

// 合意応答が期限超過を表す例外を投げた場合は DeadlineExceeded として扱う
void test_agreement_deadline_error_is_isolated() {
    ScriptedEngine black{SearchPlan::Offer, black_king_step()};
    ScriptedEngine white{SearchPlan::Move, black_king_step()};
    white.set_response(MutualImpasseResponse::Accept);
    white.set_response_fault(ResponseFault::DeadlineError);

    MatchLimits limits;
    limits.max_plies = 4;
    limits.max_engine_attempts_per_turn = 1;
    const MatchResult result = run_headless_match(black, white, agreement_position(), limits);

    assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
    assert(result.last_interaction_stop == InteractionStopReason::DeadlineExceeded);
    assert(white.responses() == 1);
}

// 拒否された申し出は対局を終わらせず、申し出た側が再試行できる
void test_declined_offer_is_retried() {
    ScriptedEngine black{SearchPlan::Offer, black_king_step()};
    ScriptedEngine white{SearchPlan::Move, black_king_step()};
    white.set_response(MutualImpasseResponse::Decline);

    MatchLimits limits;
    limits.max_plies = 4;
    const MatchResult result = run_headless_match(black, white, agreement_position(), limits);

    assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
    assert(result.last_interaction_stop == InteractionStopReason::Responded);
    assert(white.responses() == limits.max_engine_attempts_per_turn);
    assert(black.searches() == limits.max_engine_attempts_per_turn);
}

// 着手の決定の例外は試行として数え、対局の外へ出さない
void test_move_decision_exception_is_isolated() {
    ScriptedEngine black{SearchPlan::Throw, black_king_step()};
    ScriptedEngine white{SearchPlan::Move, black_king_step()};

    MatchLimits limits;
    limits.max_plies = 4;
    limits.max_engine_attempts_per_turn = 2;
    const MatchResult result = run_headless_match(black, white, agreement_position(), limits);

    assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
    assert(result.last_interaction_stop == InteractionStopReason::BackendFailed);
    assert(result.black_illegal_outputs == 0);
    assert(black.searches() == 2);
}

// std::exception を継承しない例外が合意応答で投げられても、対局の外へ出さず Decline 扱いの試行にする（#544）
void test_agreement_non_standard_exception_is_isolated() {
    ScriptedEngine black{SearchPlan::Offer, black_king_step()};
    ScriptedEngine white{SearchPlan::Move, black_king_step()};
    white.set_response(MutualImpasseResponse::Accept);
    white.set_response_fault(ResponseFault::ThrowNonStandard);

    MatchLimits limits;
    limits.max_plies = 4;
    const MatchResult result = run_headless_match(black, white, agreement_position(), limits);

    assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
    assert(result.last_interaction_stop == InteractionStopReason::BackendFailed);
    assert(white.responses() == limits.max_engine_attempts_per_turn);
    assert(black.searches() == limits.max_engine_attempts_per_turn);
}

// std::exception を継承しない例外が着手の決定で投げられても、対局の外へ出さず試行として数える（#544）
void test_move_decision_non_standard_exception_is_isolated() {
    ScriptedEngine black{SearchPlan::ThrowNonStandard, black_king_step()};
    ScriptedEngine white{SearchPlan::Move, black_king_step()};

    MatchLimits limits;
    limits.max_plies = 4;
    limits.max_engine_attempts_per_turn = 2;
    const MatchResult result = run_headless_match(black, white, agreement_position(), limits);

    assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
    assert(result.last_interaction_stop == InteractionStopReason::BackendFailed);
    assert(result.black_illegal_outputs == 0);
    assert(black.searches() == 2);
}

// 着手の決定が期限超過を表す例外を投げた場合は DeadlineExceeded として扱う
void test_move_decision_deadline_error_is_isolated() {
    ScriptedEngine black{SearchPlan::DeadlineError, black_king_step()};
    ScriptedEngine white{SearchPlan::Move, black_king_step()};

    MatchLimits limits;
    limits.max_plies = 4;
    limits.max_engine_attempts_per_turn = 1;
    const MatchResult result = run_headless_match(black, white, agreement_position(), limits);

    assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
    assert(result.last_interaction_stop == InteractionStopReason::DeadlineExceeded);
    assert(black.searches() == 1);
}

// 合意条件を知らない engine が条件外で申し出ても、応答を求めずに再試行できる
void test_rule_unaware_offer_is_retried() {
    ScriptedEngine black{SearchPlan::OfferThenMove, startpos_pawn_push()};
    ScriptedEngine white{SearchPlan::Move, startpos_pawn_push()};
    white.set_response(MutualImpasseResponse::Accept);

    MatchLimits limits;
    limits.max_plies = 1;
    const MatchResult result = run_headless_match(black, white, Position::startpos(), limits);

    assert(result.accepted_moves.size() == 1);
    assert(result.outcome.reason == GameEndReason::PlyLimit);
    assert(white.responses() == 0);
    assert(black.searches() == 2);
    assert(result.last_interaction_stop == InteractionStopReason::Responded);
}

} // namespace

int main() {
    test_contract_helpers();
    test_agreement_accepted_in_time();
    test_late_accept_is_discarded();
    test_late_response_charges_responder_clock();
    test_agreement_exception_is_isolated();
    test_agreement_deadline_error_is_isolated();
    test_declined_offer_is_retried();
    test_move_decision_exception_is_isolated();
    test_move_decision_deadline_error_is_isolated();
    test_agreement_non_standard_exception_is_isolated();
    test_move_decision_non_standard_exception_is_isolated();
    test_rule_unaware_offer_is_retried();
    return 0;
}
