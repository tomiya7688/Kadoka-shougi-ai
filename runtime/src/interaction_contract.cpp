#include "kadoka/runtime/interaction_contract.hpp"

namespace kadoka::shogi::runtime {

bool deadline_reached(std::chrono::nanoseconds elapsed, std::chrono::nanoseconds limit) noexcept {
    // 境界ちょうどを期限超過として扱い、limit=0 の決定的な試験を可能にする
    return elapsed >= limit;
}

MutualImpasseResponse effective_agreement_response(InteractionStopReason stop,
                                                   MutualImpasseResponse response) noexcept {
    // 期限内に返った Accept だけを承諾として採用する
    if (stop == InteractionStopReason::Responded && response == MutualImpasseResponse::Accept) {
        return MutualImpasseResponse::Accept;
    }
    return MutualImpasseResponse::Decline;
}

const char* interaction_kind_name(InteractionKind kind) noexcept {
    switch (kind) {
    case InteractionKind::MoveDecision:
        return "move_decision";
    case InteractionKind::MutualImpasseAgreement:
        return "mutual_impasse_agreement";
    }
    return "unknown";
}

const char* interaction_stop_reason_name(InteractionStopReason stop) noexcept {
    switch (stop) {
    case InteractionStopReason::Responded:
        return "responded";
    case InteractionStopReason::DeadlineExceeded:
        return "deadline_exceeded";
    case InteractionStopReason::BackendFailed:
        return "backend_failed";
    }
    return "unknown";
}

} // namespace kadoka::shogi::runtime
