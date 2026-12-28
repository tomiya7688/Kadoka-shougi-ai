#include "kadoka/eggra_bank/loan_policy.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace kadoka::eggra_bank {

namespace {

// 方針の値が範囲内かを検査する（閾値は0以上、危険の上限は1以下）。
void validate_policy(const LoanPolicy& policy) {
    const bool finite_non_negative = std::isfinite(policy.min_credit) && policy.min_credit >= 0.0 &&
                                     std::isfinite(policy.credit_limit) && policy.credit_limit >= 0.0 &&
                                     std::isfinite(policy.default_penalty_ratio) &&
                                     policy.default_penalty_ratio >= 0.0 && std::isfinite(policy.tolerance_weight) &&
                                     policy.tolerance_weight >= 0.0 && std::isfinite(policy.tolerance_bonus_cap) &&
                                     policy.tolerance_bonus_cap >= 0.0 && std::isfinite(policy.existing_debt_weight) &&
                                     policy.existing_debt_weight >= 0.0 && policy.max_refinance_depth >= 0;
    const bool risk_in_range =
        std::isfinite(policy.max_default_risk) && policy.max_default_risk >= 0.0 && policy.max_default_risk <= 1.0;
    if (!finite_non_negative || !risk_in_range) {
        throw std::invalid_argument("LoanPolicy の値が範囲外です");
    }
}

} // namespace

LoanDecision evaluate_loan(const DebtLedger& ledger, const LoanRequest& request, const LoanPolicy& policy) {
    validate_policy(policy);
    // 返済計画と元本の検査は validate_plan と required_repayment が行う
    validate_plan(request.plan, request.issued_ply);
    const double rate = default_interest_rate(request.type);
    const double required =
        required_repayment(request.principal, rate, request.issued_ply, request.plan.expected_maturity);

    LoanDecision decision;
    decision.required_repayment = required;
    decision.interest = required - request.principal;
    decision.credit_score = credit_score(request.plan, required);
    decision.default_risk = default_risk_from_confidence(request.plan.confidence);
    // 採算 = 見込み返済 - 元本 - 利息 - 債務不履行の罰金（危険度 * 元本 * 係数）
    decision.loan_value = request.plan.expected_repayment - request.principal - decision.interest -
                          decision.default_risk * request.principal * policy.default_penalty_ratio;

    // 再融資の由来は未知の識別子と重複を拒否し、新規の連鎖の長さを求める（旧債務の深さ + 1 の最大）
    int new_depth = 0;
    for (std::size_t i = 0; i < request.refinance_of.size(); ++i) {
        const DebtId old_id = request.refinance_of[i];
        if (std::find(request.refinance_of.begin(), request.refinance_of.begin() + static_cast<std::ptrdiff_t>(i),
                      old_id) != request.refinance_of.begin() + static_cast<std::ptrdiff_t>(i)) {
            throw std::invalid_argument("refinance_of に同じ識別子が重複しています");
        }
        new_depth = std::max(new_depth, ledger.refinance_depth(old_id) + 1);
    }

    // 判定順は件数・残高・危険・返済能力・再融資の連鎖
    const int issued = request.issued_ply;
    if (ledger.open_count(issued) >= static_cast<std::size_t>(ledger.config().max_open_debts)) {
        decision.reason = LoanReason::TooManyOpenDebts;
    } else if (ledger.total_outstanding(issued) + request.principal > policy.credit_limit) {
        decision.reason = LoanReason::CreditLimitExceeded;
    } else if (decision.default_risk > policy.max_default_risk) {
        decision.reason = LoanReason::HighDefaultRisk;
    } else if (decision.credit_score < policy.min_credit) {
        decision.reason = LoanReason::LowCredit;
    } else if (new_depth > policy.max_refinance_depth) {
        decision.reason = LoanReason::RefinanceLimitExceeded;
    } else {
        decision.reason = LoanReason::Approved;
        decision.approved = true;
    }
    return decision;
}

LoanDecision commit_loan(DebtLedger& ledger, const LoanRequest& request, const LoanPolicy& policy) {
    LoanDecision decision = evaluate_loan(ledger, request, policy);
    // 承認された申込みだけを帳簿へ発行する（候補の試算では発行しない）
    if (decision.approved) {
        decision.id = ledger.issue(request.type, request.principal, request.issued_ply, request.plan);
        // 再融資の由来を新規債務ごとに記録する（evaluate_loan で未知と重複は拒否済み）
        for (const DebtId old_id : request.refinance_of) {
            ledger.record_refinance(decision.id, old_id);
        }
    }
    return decision;
}

double bank_score(double base_value, const LoanDecision& decision, double existing_outstanding,
                  const LoanPolicy& policy) {
    validate_policy(policy);
    if (!std::isfinite(base_value)) {
        throw std::invalid_argument("base_value は有限値である必要があります");
    }
    if (!std::isfinite(existing_outstanding) || existing_outstanding < 0.0) {
        throw std::invalid_argument("existing_outstanding は0以上の有限値である必要があります");
    }
    // 承認された申込みだけ許容ボーナスと新規の危険を計上する
    double tolerance_bonus = 0.0;
    double new_default_risk = 0.0;
    if (decision.approved) {
        tolerance_bonus = std::clamp(decision.loan_value * policy.tolerance_weight, 0.0, policy.tolerance_bonus_cap);
        new_default_risk = decision.default_risk;
    }
    // 既存の未返済残高は返済予定と二重計上せず、別のペナルティとして引く
    return base_value + tolerance_bonus - policy.existing_debt_weight * existing_outstanding - new_default_risk;
}

} // namespace kadoka::eggra_bank
