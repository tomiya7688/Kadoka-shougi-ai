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

    return 0;
}
