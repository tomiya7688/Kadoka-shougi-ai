#include "kadoka/runtime/illegal_action_feedback.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::shogi::runtime {

IllegalActionFeedback make_action_feedback(const Position& before, const NativeActionApplication& application) {
    if (application.result.status == ActionResultStatus::Illegal) {
        if (application.next_position.has_value() || application.resigned) {
            throw std::invalid_argument("illegal action must not carry next position or resignation");
        }
        // 違法手では盤面と手番を変えず、同じ手番のまま再入力させる
        return IllegalActionFeedback{
            true,
            application.result.reason.value_or(std::string("illegal_move")),
            before.to_sfen(),
            before.side_to_move(),
            true,
            application.result.reason.value_or(std::string("illegal_move")),
        };
    }

    if (application.resigned) {
        return IllegalActionFeedback{
            false, std::string{}, before.to_sfen(), before.side_to_move(), false, std::string{},
        };
    }

    if (!application.next_position.has_value()) {
        throw std::invalid_argument("accepted action requires next position");
    }
    const Position& after = *application.next_position;
    return IllegalActionFeedback{
        false, std::string{}, after.to_sfen(), after.side_to_move(), false, std::string{},
    };
}

ActionFeedbackResult apply_action_with_feedback(const Position& position, const PlayerAction& action,
                                                const IllegalActionHook& hook) {
    NativeActionApplication application = apply_player_action(position, action);
    IllegalActionFeedback feedback = make_action_feedback(position, application);

    if (feedback.illegal && hook) {
        hook(feedback);
    }

    return ActionFeedbackResult{
        std::move(application.next_position),
        std::move(feedback),
        application.resigned,
    };
}

} // namespace kadoka::shogi::runtime
