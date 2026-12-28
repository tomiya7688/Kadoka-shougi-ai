#undef NDEBUG
#include "kadoka/runtime/headless_match.hpp"

#include <cassert>
#include <chrono>
#include <stdexcept>
#include <stop_token>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;
using std::chrono::milliseconds;

namespace {

// 先手玉が敵陣にあり、合意持将棋の手続きが成立する局面
constexpr const char* kOfferSfen = "9/4K4/9/9/9/9/9/4k4/9 b - 1";

/*
{
  "責務": { "make_backend": "着手と合意応答の関数から試験用の AIBackend を作る" },
  "引数": { "decide": "着手の関数", "respond": "合意応答の関数" },
  "戻り値": { "backend": "FunctionAIBackend" }
}
*/
FunctionAIBackend make_backend(FunctionAIBackend::DecideFunction decide,
                               FunctionAIBackend::MutualImpasseResponseFunction respond = {}) {
    return FunctionAIBackend{AIBackendKind::Native, "test", std::move(decide), std::move(respond)};
}

/*
{
  "責務": { "offer": "常に合意持将棋を申し出る決定を返す" },
  "戻り値": { "result": "申し出の決定" }
}
*/
SearchResult offer(const Position&, const SearchLimits&) {
    SearchResult result;
    result.action = EngineAction::OfferMutualImpasse;
    return result;
}

/*
{
  "責務": { "WaitingBackend": "人の入力待ちを模し、期限か中断が来るまで戻らない協調的な相手" }
}
*/
class WaitingBackend final : public AIBackend {
  public:
    [[nodiscard]] AIBackendKind kind() const noexcept override {
        return AIBackendKind::Native;
    }
    [[nodiscard]] std::string name() const override {
        return "waiting";
    }
    [[nodiscard]] SearchResult decide(const Position& position, const SearchLimits& limits) override {
        return offer(position, limits);
    }
    /*
    {
      "責務": { "decide_within": "期限を過ぎてから合法手を返す（遅延応答）" },
      "引数": { "context": "期限" },
      "戻り値": { "result": "遅れた指し手" }
    }
    */
    [[nodiscard]] SearchResult decide_within(const Position&, const SearchLimits&,
                                             const InteractionContext& context) override {
        assert(context.deadline.has_value());
        while (!context.expired()) {
        }
        SearchResult result;
        result.best_move = Move{Square{7, 7}, Square{7, 6}, PieceType::None, false};
        return result;
    }
    /*
    {
      "責務": { "respond_within": "期限を過ぎてから承諾する（遅延応答）" },
      "引数": { "context": "期限" },
      "戻り値": { "response": "遅れた承諾" }
    }
    */
    [[nodiscard]] MutualImpasseResponse respond_within(const Position&, const InteractionContext& context) override {
        assert(context.deadline.has_value());
        while (!context.expired()) {
        }
        return MutualImpasseResponse::Accept;
    }
};

/*
{
  "責務": { "DeadlineAwareEngine": "native の協調中断の口に期限が渡ることを確かめる engine" }
}
*/
class DeadlineAwareEngine final : public Engine, public CooperativeEngine {
  public:
    bool saw_deadline{false};
    [[nodiscard]] std::string name() const override {
        return "aware";
    }
    [[nodiscard]] SearchResult search(const Position&, const SearchLimits&) override {
        assert(false);
        return {};
    }
    /*
    {
      "責務": { "search_within": "期限の有無を記録して投了する" },
      "引数": { "context": "期限" },
      "戻り値": { "result": "投了" }
    }
    */
    [[nodiscard]] SearchResult search_within(const Position&, const SearchLimits& limits,
                                             const InteractionContext& context) override {
        saw_deadline = context.deadline.has_value() && limits.time_limit == milliseconds(5000);
        SearchResult result;
        result.action = EngineAction::Resign;
        return result;
    }
    [[nodiscard]] MutualImpasseResponse answer_within(const Position&, const InteractionContext&) override {
        return MutualImpasseResponse::Decline;
    }
};

/*
{
  "責務": { "ThrowingEngine": "探索で例外を送出する engine" }
}
*/
class ThrowingEngine final : public Engine {
  public:
    [[nodiscard]] std::string name() const override {
        return "throwing";
    }
    [[nodiscard]] SearchResult search(const Position&, const SearchLimits&) override {
        throw std::runtime_error("boom");
    }
};

/*
{
  "責務": { "test_classification": "停止理由の境界と競合の優先順位を検証する" }
}
*/
void test_classification() {
    constexpr std::chrono::nanoseconds budget{100};
    using Stop = InteractionStop;
    using Error = InteractionError;
    static_assert(classify_interaction(budget, budget, false, Error::None) == Stop::Completed);
    static_assert(classify_interaction(budget, std::chrono::nanoseconds{101}, false, Error::None) ==
                  Stop::DeadlineExceeded);
    // 期限超過と中断が同時なら期限超過を優先し、中断で時間切れを逃れられないようにする
    static_assert(classify_interaction(budget, std::chrono::nanoseconds{101}, true, Error::Cancelled) ==
                  Stop::DeadlineExceeded);
    static_assert(classify_interaction(budget, budget, true, Error::None) == Stop::Cancelled);
    static_assert(classify_interaction(budget, budget, false, Error::Timeout) == Stop::DeadlineExceeded);
    static_assert(classify_interaction(budget, std::chrono::nanoseconds{99}, false, Error::Timeout) ==
                  Stop::NoResponse);
    static_assert(classify_interaction(std::nullopt, budget, false, Error::Other) == Stop::Failed);
}

/*
{
  "責務": { "test_agreement": "合意応答の承諾・拒否・無応答・遅延・失敗・中断を検証する" }
}
*/
void test_agreement() {
    const Position initial = Position::from_sfen(kOfferSfen);
    MatchLimits limits;
    limits.max_engine_attempts_per_turn = 2;
    auto proposer = make_backend(offer);

    int asked = 0;
    auto refuser = make_backend(offer, [&](const Position&) {
        ++asked;
        return MutualImpasseResponse::Decline;
    });
    MatchResult result = run_headless_match(proposer, refuser, initial, limits);
    assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
    assert(asked == 2);
    assert(result.interruptions.empty());

    auto accepter = make_backend(offer, [](const Position&) { return MutualImpasseResponse::Accept; });
    result = run_headless_match(proposer, accepter, initial, limits);
    assert(result.outcome.reason == GameEndReason::Impasse);

    WaitingBackend late;
    limits.agreement_response_timeout = milliseconds(1);
    limits.white_time_control = PlayerTimeControl{milliseconds(60000), milliseconds(0)};
    result = run_headless_match(proposer, late, initial, limits);
    assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
    assert(result.interruptions.size() == 2);
    assert(result.interruptions[0].stop == InteractionStop::DeadlineExceeded);
    assert(result.interruptions[0].side == Color::White);
    // 応答側の対局時計には加算しない
    assert(result.clock.white_elapsed.count() == 0);
    assert(result.clock.white_main_remaining == milliseconds(60000));

    for (const bool silent : {true, false}) {
        auto broken = make_backend(offer, [silent](const Position&) -> MutualImpasseResponse {
            if (silent)
                throw InteractionTimeoutError("silent");
            throw std::runtime_error("crash");
        });
        result = run_headless_match(proposer, broken, initial, MatchLimits{.max_engine_attempts_per_turn = 1});
        assert(result.outcome.reason == GameEndReason::EngineAttemptLimit);
        assert(result.interruptions.size() == 1);
        assert(result.interruptions[0].stop == (silent ? InteractionStop::NoResponse : InteractionStop::Failed));
    }

    std::stop_source source;
    auto canceller = make_backend(offer, [&](const Position&) {
        source.request_stop();
        return MutualImpasseResponse::Accept;
    });
    MatchLimits cancel_limits;
    cancel_limits.cancel = source.get_token();
    result = run_headless_match(proposer, canceller, initial, cancel_limits);
    assert(result.outcome.reason == GameEndReason::InteractionInterrupted);
    assert(!result.outcome.winner.has_value());
    assert(result.interruptions.back().kind == InteractionKind::MutualImpasseResponse);
    assert(result.interruptions.back().stop == InteractionStop::Cancelled);
}

/*
{
  "責務": { "test_moves": "着手の無応答・例外・遅延・中断と合法手の再試行を検証する" }
}
*/
void test_moves() {
    const Position start = Position::startpos();
    auto silent = make_backend(
        [](const Position&, const SearchLimits&) -> SearchResult { throw InteractionTimeoutError("silent"); });
    auto other = make_backend(offer);
    MatchResult result = run_headless_match(silent, other, start);
    assert(result.outcome.result == GameResult::Unresolved);
    assert(result.outcome.reason == GameEndReason::InteractionInterrupted);
    assert(result.stopped_side == Color::Black);
    assert(result.interruptions.back().stop == InteractionStop::NoResponse);

    ThrowingEngine first;
    ThrowingEngine second;
    NativeEngineBackend first_backend{first};
    NativeEngineBackend second_backend{second};
    result = run_headless_match(first_backend, second_backend, start);
    assert(result.interruptions.back().stop == InteractionStop::Failed);
    assert(result.interruptions.back().message == "boom");
    bool rethrown = false;
    try {
        (void)run_headless_match(first, second, start);
    } catch (const std::runtime_error&) {
        rethrown = true;
    }
    assert(rethrown);

    WaitingBackend late;
    MatchLimits limits;
    limits.move_response_timeout = milliseconds(1);
    result = run_headless_match(late, other, start, limits);
    assert(result.outcome.reason == GameEndReason::InteractionInterrupted);
    assert(result.interruptions.back().stop == InteractionStop::DeadlineExceeded);
    assert(result.accepted_moves.empty());

    MatchLimits timed;
    timed.black_time_control = PlayerTimeControl{milliseconds(0), milliseconds(1)};
    result = run_headless_match(late, other, start, timed);
    assert(result.outcome.reason == GameEndReason::TimeForfeit);
    assert(result.outcome.winner == Color::White);

    std::stop_source source;
    source.request_stop();
    MatchLimits cancelled;
    cancelled.cancel = source.get_token();
    result = run_headless_match(silent, other, start, cancelled);
    assert(result.interruptions.back().stop == InteractionStop::Cancelled);

    int calls = 0;
    auto retrying = make_backend([&](const Position&, const SearchLimits&) {
        SearchResult decision;
        decision.best_move =
            Move{Square{7, 7}, Square{7, static_cast<std::uint8_t>(++calls == 1 ? 5 : 6)}, PieceType::None, false};
        return decision;
    });
    MatchLimits one_ply;
    one_ply.max_plies = 1;
    result = run_headless_match(retrying, other, start, one_ply);
    assert(result.black_illegal_outputs == 1);
    assert(result.accepted_moves.size() == 1);

    DeadlineAwareEngine aware;
    MatchLimits aware_limits;
    aware_limits.move_response_timeout = milliseconds(5000);
    result = run_headless_match(aware, aware, start, aware_limits);
    assert(result.outcome.reason == GameEndReason::Resignation);
    assert(aware.saw_deadline);
}

} // namespace

int main() {
    test_classification();
    test_agreement();
    test_moves();
    return 0;
}
