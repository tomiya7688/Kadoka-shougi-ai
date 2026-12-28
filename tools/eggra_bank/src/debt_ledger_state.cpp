#include "kadoka/eggra_bank/debt_ledger_state.hpp"

#include "kadoka/attack.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::eggra_bank {

DebtLedgerState::DebtLedgerState(shogi::Color owner, LoanPolicy policy, DetectorConfig config)
    : owner_(owner), policy_(policy), config_(config) {}

void DebtLedgerState::on_game_start(const shogi::Position& start) {
    ledger_ = DebtLedger(ledger_.config());
    material_ = material_balance(start, owner_, config_);
    shelter_ = king_shelter(start, owner_);
    pending_.reset();
    statuses_.clear();
    events_.clear();
}

MovePreview DebtLedgerState::preview(const shogi::Position& before, const shogi::Move& move,
                                     const std::vector<std::vector<shogi::Move>>& continuations,
                                     double base_value) const {
    if (before.side_to_move() != owner_) {
        throw std::invalid_argument("持ち主の手番の局面が必要です");
    }
    const int ply = static_cast<int>(before.ply());
    MovePreview result;
    // 1手で複数の債務が出る場合に上限を合算するため、帳簿の写しへ順に発行する
    DebtLedger copy = ledger_;
    LoanDecision combined;
    combined.approved = true;
    for (const DetectedDebt& debt : detect_debts(before, move, config_)) {
        const LoanRequest request{debt.type, debt.principal, ply,
                                  build_repayment_plan(before, move, continuations, debt.type, config_)};
        const LoanDecision decision = commit_loan(copy, request, policy_);
        result.requests.push_back(request);
        result.decisions.push_back(decision);
        result.approved = result.approved && decision.approved;
        combined.loan_value += decision.loan_value;
        combined.default_risk = std::max(combined.default_risk, decision.default_risk);
    }
    combined.approved = result.approved && !result.requests.empty();
    result.score = bank_score(base_value, combined, ledger_.total_outstanding(ply), policy_);
    return result;
}

void DebtLedgerState::select(const shogi::Move& move, MovePreview preview) {
    pending_ = std::make_pair(move, std::move(preview));
}

void DebtLedgerState::record(BankEventKind kind, DebtId id, double amount, int ply) {
    // 識別子は発行順の連番なので添字は id - 1
    const DebtEntry& entry = ledger_.entries().at(id - 1);
    events_.push_back(BankEvent{kind, ply, id, entry.type, amount, ledger_.outstanding(id, ply),
                                ledger_.total_outstanding(ply), entry.plan.expected_repayment,
                                entry.plan.expected_maturity, entry.plan.confidence});
}

void DebtLedgerState::pay(DebtType type, double amount, int ply) {
    for (const RepaymentAllocation& part : ledger_.repay_type(type, amount, ply)) {
        record(BankEventKind::Payment, part.id, part.amount, ply);
    }
}

void DebtLedgerState::on_transition(const shogi::Position& before, shogi::Move move, const shogi::Position& after) {
    const int ply = static_cast<int>(after.ply());
    const bool own_move = before.side_to_move() == owner_;

    // 返済は発行より先に行い、同じ手で発行した債務は返済しない
    if (own_move && shogi::is_in_check(after, shogi::opposite(owner_))) {
        pay(DebtType::Tempo, config_.tempo_unit, ply);
    }
    if (!own_move) {
        const double material = material_balance(after, owner_, config_);
        const int shelter = king_shelter(after, owner_);
        pay(DebtType::Material, std::max(0.0, material - material_), ply);
        pay(DebtType::KingSafety, config_.king_safety_unit * std::max(0, shelter - shelter_), ply);
        material_ = material;
        shelter_ = shelter;
    }

    if (own_move && pending_) {
        const auto& [selected, preview] = *pending_;
        if (selected.from == move.from && selected.to == move.to && selected.drop_piece == move.drop_piece &&
            selected.promote == move.promote) {
            for (const LoanRequest& request : preview.requests) {
                // 否認が1件でもある手は発行せず、否認の事象だけを残す
                if (!preview.approved) {
                    events_.push_back(BankEvent{BankEventKind::LoanRejected, ply, 0, request.type, request.principal,
                                                0.0, ledger_.total_outstanding(ply), request.plan.expected_repayment,
                                                request.plan.expected_maturity, request.plan.confidence});
                    continue;
                }
                const LoanDecision decision = commit_loan(ledger_, request, policy_);
                if (decision.id != 0) {
                    statuses_.push_back(DebtStatus::Open);
                    record(BankEventKind::LoanIssued, decision.id, request.principal, ply);
                }
            }
        }
        pending_.reset();
    }

    for (std::size_t i = 0; i < statuses_.size(); ++i) {
        const DebtId id = ledger_.entries()[i].id;
        const DebtStatus status = ledger_.status(id, ply);
        if (status == statuses_[i]) {
            continue;
        }
        statuses_[i] = status;
        if (status == DebtStatus::Closed) {
            record(BankEventKind::FullyRepaid, id, 0.0, ply);
        } else if (status == DebtStatus::Delinquent) {
            record(BankEventKind::Delinquent, id, 0.0, ply);
        } else if (status == DebtStatus::Default) {
            record(BankEventKind::Default, id, 0.0, ply);
        }
    }
}

} // namespace kadoka::eggra_bank
