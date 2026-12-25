#include "kadoka/merry_slime/move_selector.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::merry_slime {

MoveSelection MoveSelector::select(const FusionDecision& decision, std::span<const std::string> legal_moves,
                                   bool deadline_passed) {
    // 合法手の判定（統合の手が合法手に含まれるかを確かめる）（Issue #443）
    const auto is_legal = [&legal_moves](const std::string& move) {
        return std::find(legal_moves.begin(), legal_moves.end(), move) != legal_moves.end();
    };

    // 1: 統合の手が合法手でなければ拒否する（Issue #443）
    if (decision.move_usi.has_value() && !is_legal(*decision.move_usi))
        throw std::invalid_argument("move selector: fusion move is not legal");

    MoveSelection selection;
    selection.fusion_reason = decision.reason;

    // 2: 合法手が無ければ、手を返さない（Issue #443）
    if (legal_moves.empty()) {
        selection.source = SelectionSource::NoLegalMove;
        return selection;
    }

    // 3: 期限切れで、完了済みの最後の手が合法ならそれへ戻す（Issue #498）
    if (deadline_passed && last_completed_.has_value() && is_legal(*last_completed_)) {
        selection.move_usi = last_completed_;
        selection.source = SelectionSource::LastCompleted;
        return selection;
    }

    // 4: 統合の手があればそれを返す。期限内なら完了済みの手として記録する（Issue #443）
    if (decision.move_usi.has_value()) {
        selection.move_usi = decision.move_usi;
        selection.source = SelectionSource::Fusion;
        if (!deadline_passed)
            last_completed_ = decision.move_usi;
        return selection;
    }

    // 5: どちらも無ければ合法手の先頭を返す（Issue #443）
    selection.move_usi = std::string(legal_moves.front());
    selection.source = SelectionSource::FirstLegal;
    return selection;
}

const std::optional<std::string>& MoveSelector::last_completed() const noexcept {
    return last_completed_;
}

void MoveSelector::clear() noexcept {
    last_completed_.reset();
}

} // namespace kadoka::merry_slime
