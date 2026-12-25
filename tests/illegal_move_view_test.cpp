#undef NDEBUG
#include "kadoka/runtime/illegal_move_view.hpp"

#include <cassert>
#include <stdexcept>
#include <string>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

int main() {
    /* 開始局面で、違法手の表示・盤面不変・同じ手番での再操作・合法手への復帰を確認する */
    {
        const Position start = Position::startpos();
        const std::string before = start.to_sfen();

        /* 違法手 7g7e を適用し、その結果から表示状態を作る */
        const NativeActionApplication illegal =
            apply_player_action(start, PlayerAction::move_action(move_from_usi("7g7e")));
        assert(illegal.result.status == ActionResultStatus::Illegal);
        assert(!illegal.next_position.has_value());

        const IllegalMoveNotice notice = make_illegal_move_notice(illegal.result, start);
        /* 表示があり、理由と文言と発話フックの入口が入っている */
        assert(notice.visible);
        assert(notice.reason == "illegal_move");
        assert(!notice.message.empty());
        assert(notice.character_event == "illegal_move");
        /* 盤面・手番は違法手の前と同じで、終局は生成しない */
        assert(notice.position.to_sfen() == before);
        assert(notice.side_to_move == Color::Black);
        assert(notice.retry_allowed);
        assert(!notice.terminal);
        /* 元の局面は変更されない */
        assert(start.to_sfen() == before);
    }

    /* 合法手は表示を出さず、続けて通常どおり手番が進む */
    {
        const Position start = Position::startpos();
        const NativeActionApplication legal =
            apply_player_action(start, PlayerAction::move_action(move_from_usi("7g7f")));
        assert(legal.result.status == ActionResultStatus::Accepted);

        const IllegalMoveNotice notice = make_illegal_move_notice(legal.result, start);
        assert(!notice.visible);
        assert(notice.message.empty());
        assert(!notice.retry_allowed);
        assert(!notice.terminal);
        assert(notice.character_event.empty());

        assert(legal.next_position.has_value());
        assert(legal.next_position->side_to_move() == Color::White);
    }

    /* 未知の理由は理由コードを文言に含める */
    {
        const Position start = Position::startpos();
        const ActionResult unknown{ActionResultStatus::Illegal, std::string("pawn_drop_mate")};
        const IllegalMoveNotice notice = make_illegal_move_notice(unknown, start);
        assert(notice.visible);
        assert(notice.reason == "pawn_drop_mate");
        assert(notice.message.find("pawn_drop_mate") != std::string::npos);
        assert(notice.position.to_sfen() == start.to_sfen());
    }

    /* reason の無い Illegal は不正な入力として拒否する */
    {
        const Position start = Position::startpos();
        bool failed = false;
        try {
            (void)make_illegal_move_notice(ActionResult{ActionResultStatus::Illegal, std::nullopt}, start);
        } catch (const std::invalid_argument&) {
            failed = true;
        }
        assert(failed);
    }

    /* 違法手では盤面も手番も変わらず、同じ手番のまま表示と再操作ができる（#87） */
    {
        const Position start = Position::startpos();
        const std::string before = start.to_sfen();

        const ActionStepOutcome first =
            apply_action_with_illegal_feedback(start, PlayerAction::move_action(move_from_usi("7g7e")));
        assert(!first.advanced);
        assert(!first.resigned);
        assert(first.notice.visible);
        assert(first.notice.reason == "illegal_move");
        assert(first.notice.character_event == "illegal_move");
        assert(first.notice.retry_allowed);
        assert(!first.notice.terminal);
        /* 盤面と手番は違法手の前と同じ */
        assert(first.position.to_sfen() == before);
        assert(first.position.side_to_move() == Color::Black);
        assert(first.notice.side_to_move == Color::Black);

        /* 同じ局面に対して、もう一度違法手を受けても同じ手番のまま */
        const ActionStepOutcome second =
            apply_action_with_illegal_feedback(first.position, PlayerAction::move_action(move_from_usi("5e5c")));
        assert(!second.advanced);
        assert(second.notice.visible);
        assert(second.position.to_sfen() == before);
        assert(second.position.side_to_move() == Color::Black);
        /* 入力の局面は変更されない */
        assert(start.to_sfen() == before);
    }

    /* 違法手の後の合法手で通常どおり進み、続く指し手も手番どおりに受理される（#87） */
    {
        const Position start = Position::startpos();
        const ActionStepOutcome illegal =
            apply_action_with_illegal_feedback(start, PlayerAction::move_action(move_from_usi("7g7e")));
        assert(!illegal.advanced);

        const ActionStepOutcome legal =
            apply_action_with_illegal_feedback(illegal.position, PlayerAction::move_action(move_from_usi("7g7f")));
        assert(legal.advanced);
        assert(!legal.notice.visible);
        assert(!legal.notice.retry_allowed);
        assert(legal.position.side_to_move() == Color::White);
        assert(legal.position.to_sfen() == start.after_move(move_from_usi("7g7f")).to_sfen());

        /* 白番で白の合法手を受理し、手番が黒へ戻る */
        const ActionStepOutcome white_move =
            apply_action_with_illegal_feedback(legal.position, PlayerAction::move_action(move_from_usi("3c3d")));
        assert(white_move.advanced);
        assert(white_move.position.side_to_move() == Color::Black);

        /* 白番で黒の手を指すと違法手になり、白番のまま */
        const ActionStepOutcome wrong_side =
            apply_action_with_illegal_feedback(legal.position, PlayerAction::move_action(move_from_usi("2h7h")));
        assert(!wrong_side.advanced);
        assert(wrong_side.notice.visible);
        assert(wrong_side.position.side_to_move() == Color::White);
    }

    /* 投了は局面を変えず、違法手の表示も出さない（終局結果は呼び出し側が作る） */
    {
        const Position start = Position::startpos();
        const std::string before = start.to_sfen();
        const ActionStepOutcome resign = apply_action_with_illegal_feedback(start, PlayerAction::resign_action());
        assert(resign.resigned);
        assert(!resign.advanced);
        assert(!resign.notice.visible);
        assert(resign.position.to_sfen() == before);
    }

    return 0;
}
