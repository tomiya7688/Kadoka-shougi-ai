#undef NDEBUG
#include "kadoka/runtime/illegal_action_feedback.hpp"

#include <cassert>
#include <stdexcept>
#include <string>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

constexpr const char* kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

} // namespace

int main() {
    const Position start = Position::from_sfen(kStartSfen);
    const std::string start_sfen = start.to_sfen();

    {
        // 合法手は通常進行になり、違法表示にならない
        const ActionFeedbackResult result =
            apply_action_with_feedback(start, PlayerAction::move_action(move_from_usi("7g7f")));
        assert(result.next_position.has_value());
        assert(!result.feedback.illegal);
        assert(!result.feedback.retry_allowed);
        assert(result.feedback.side_to_move == Color::White);
        assert(result.feedback.sfen == result.next_position->to_sfen());
        assert(!result.resigned);
    }

    {
        // 違法手は盤面と手番を変えず、同じ手番で再操作できる状態になる
        bool hook_called = false;
        std::string hook_reason;
        const IllegalActionHook hook = [&](const IllegalActionFeedback& feedback) {
            hook_called = true;
            hook_reason = feedback.speech_hook;
        };

        const ActionFeedbackResult result =
            apply_action_with_feedback(start, PlayerAction::move_action(move_from_usi("7g7e")), hook);
        assert(!result.next_position.has_value());
        assert(!result.resigned);
        assert(result.feedback.illegal);
        assert(result.feedback.reason == "illegal_move");
        assert(result.feedback.speech_hook == "illegal_move");
        assert(result.feedback.retry_allowed);
        assert(result.feedback.sfen == start_sfen);
        assert(result.feedback.side_to_move == Color::Black);
        assert(hook_called);
        assert(hook_reason == "illegal_move");
        assert(start.to_sfen() == start_sfen);
    }

    {
        // 違法手の後に、同じ局面で合法手を渡すと通常進行になる
        const ActionFeedbackResult illegal =
            apply_action_with_feedback(start, PlayerAction::move_action(move_from_usi("5e5c")));
        assert(illegal.feedback.illegal);
        assert(illegal.feedback.side_to_move == Color::Black);

        bool hook_called = false;
        const ActionFeedbackResult retry =
            apply_action_with_feedback(start, PlayerAction::move_action(move_from_usi("7g7f")),
                                       [&](const IllegalActionFeedback&) { hook_called = true; });
        assert(retry.next_position.has_value());
        assert(!retry.feedback.illegal);
        assert(!hook_called);
        assert(retry.next_position->side_to_move() == Color::White);
    }

    {
        // 投了は違法手ではないので、表示の違法状態を作らない
        const ActionFeedbackResult result = apply_action_with_feedback(start, PlayerAction::resign_action());
        assert(result.resigned);
        assert(!result.next_position.has_value());
        assert(!result.feedback.illegal);
        assert(!result.feedback.retry_allowed);
        assert(result.feedback.sfen == start_sfen);
    }

    {
        // 矛盾した適用結果（違法なのに次の局面がある）は拒否する
        const NativeActionApplication inconsistent{
            ActionResult{ActionResultStatus::Illegal, std::string("illegal_move")},
            start,
            false,
        };
        bool failed = false;
        try {
            (void)make_action_feedback(start, inconsistent);
        } catch (const std::invalid_argument&) {
            failed = true;
        }
        assert(failed);
    }

    {
        // 合法なのに次の局面が無い適用結果も拒否する
        const NativeActionApplication missing{
            ActionResult{ActionResultStatus::Accepted, std::nullopt},
            std::nullopt,
            false,
        };
        bool failed = false;
        try {
            (void)make_action_feedback(start, missing);
        } catch (const std::invalid_argument&) {
            failed = true;
        }
        assert(failed);
    }

    return 0;
}
