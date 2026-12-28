#include "kadoka/eggra_bank/pure_registry.hpp"

#include <stdexcept>

namespace kadoka::eggra_bank {

double evaluate_pure(std::string_view id, const PureInput& input) {
    const DebtLedger empty;
    const LoanRequest& request = input.request;
    if (id == "pure_material_debt_v1") {
        return request.type == DebtType::Material ? request.principal : 0.0;
    }
    if (id == "pure_debt_ledger_v1") {
        DebtLedger ledger;
        const DebtId debt = ledger.issue(request.type, request.principal, request.issued_ply, request.plan);
        return ledger.outstanding(debt, input.ply);
    }
    if (id == "pure_repayment_plan_v1") {
        validate_plan(request.plan, request.issued_ply);
        return request.plan.expected_repayment * request.plan.confidence;
    }
    if (id == "pure_interest_cost_v1") {
        return evaluate_loan(empty, request, input.policy).interest;
    }
    if (id == "pure_default_risk_v1") {
        return default_risk_from_confidence(request.plan.confidence);
    }
    if (id == "pure_loan_approval_v1") {
        return evaluate_loan(empty, request, input.policy).approved ? 1.0 : 0.0;
    }
    if (id == "pure_bank_score_v1") {
        return bank_score(input.base_value, evaluate_loan(empty, request, input.policy), input.existing_outstanding,
                          input.policy);
    }
    throw std::invalid_argument("未登録の Pure/Reference の機械名です");
}

} // namespace kadoka::eggra_bank
