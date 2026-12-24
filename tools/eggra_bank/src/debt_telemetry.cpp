#include "kadoka/eggra_bank/debt_telemetry.hpp"

#include <stdexcept>

namespace kadoka::eggra_bank {

namespace {

// 手数が負なら不正として例外を投げる。
void require_ply(int ply) {
    if (ply < 0) {
        throw std::invalid_argument("手数は 0 以上である必要があります");
    }
}

// 状態の変化を記録するイベントの種類へ対応づける（記録しない状態は nullopt 相当の false を返す）。
bool event_for_status(DebtStatus status, DebtEventKind& kind) {
    switch (status) {
    case DebtStatus::Closed:
        kind = DebtEventKind::FullyRepaid;
        return true;
    case DebtStatus::Delinquent:
        kind = DebtEventKind::Delinquent;
        return true;
    case DebtStatus::Default:
        kind = DebtEventKind::Default;
        return true;
    case DebtStatus::Open:
        return false;
    }
    return false;
}

} // namespace

std::string_view to_string(DebtEventKind kind) {
    switch (kind) {
    case DebtEventKind::LoanIssued:
        return "LOAN_ISSUED";
    case DebtEventKind::Payment:
        return "PAYMENT";
    case DebtEventKind::FullyRepaid:
        return "FULLY_REPAID";
    case DebtEventKind::Delinquent:
        return "DELINQUENT";
    case DebtEventKind::Default:
        return "DEFAULT";
    case DebtEventKind::Refinanced:
        return "REFINANCED";
    case DebtEventKind::DebtSpiral:
        return "DEBT_SPIRAL";
    }
    throw std::invalid_argument("未知の債務イベントの種類です");
}

void DebtTelemetry::record_issue(const DebtLedger& ledger, DebtId id) {
    for (const DebtEntry& entry : ledger.entries()) {
        if (entry.id == id) {
            // 発行時点の状態は Open なので、観測の基準も Open とする
            events_.push_back(DebtEvent{DebtEventKind::LoanIssued, id, entry.issued_ply, entry.principal});
            last_status_[id] = DebtStatus::Open;
            return;
        }
    }
    throw std::invalid_argument("未知の債務の識別子です");
}

void DebtTelemetry::record_repayment(const std::vector<RepaymentAllocation>& allocations, int ply) {
    require_ply(ply);
    for (const RepaymentAllocation& allocation : allocations) {
        events_.push_back(DebtEvent{DebtEventKind::Payment, allocation.id, ply, allocation.amount});
    }
}

void DebtTelemetry::observe(const DebtLedger& ledger, int ply) {
    require_ply(ply);
    for (const DebtEntry& entry : ledger.entries()) {
        const DebtStatus now = ledger.status(entry.id, ply);
        auto found = last_status_.find(entry.id);
        const DebtStatus before = (found == last_status_.end()) ? DebtStatus::Open : found->second;
        if (now == before) {
            continue;
        }
        last_status_[entry.id] = now;
        DebtEventKind kind = DebtEventKind::LoanIssued;
        if (event_for_status(now, kind)) {
            events_.push_back(DebtEvent{kind, entry.id, ply, ledger.outstanding(entry.id, ply)});
        }
    }
}

const std::vector<DebtEvent>& DebtTelemetry::events() const noexcept {
    return events_;
}

std::size_t DebtTelemetry::count(DebtEventKind kind) const noexcept {
    std::size_t n = 0;
    for (const DebtEvent& event : events_) {
        if (event.kind == kind) {
            ++n;
        }
    }
    return n;
}

void DebtTelemetry::record_refinance(const DebtLedger& ledger, DebtId new_id, int ply) {
    if (ply < 0) {
        throw std::invalid_argument("手数は0以上である必要があります");
    }
    // 由来が無い・未知の識別子は refinanced_from が拒否する
    const std::vector<DebtId> olds = ledger.refinanced_from(new_id);
    if (olds.empty()) {
        throw std::invalid_argument("再融資の由来がありません");
    }
    // 旧債務ごとに、充当された時点の残高を額として記録する（由来の記録順）
    for (const DebtId old_id : olds) {
        events_.push_back(DebtEvent{DebtEventKind::Refinanced, new_id, ply, ledger.outstanding(old_id, ply), old_id});
    }
    if (ledger.is_debt_spiral(new_id)) {
        events_.push_back(
            DebtEvent{DebtEventKind::DebtSpiral, new_id, ply, static_cast<double>(ledger.refinance_depth(new_id)), 0});
    }
}

} // namespace kadoka::eggra_bank
