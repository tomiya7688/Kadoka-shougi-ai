#include "kadoka/specialty/debt_bank_objective.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace kadoka::specialty {
namespace {

/*
{
  "責務": "clamp_unit: 値を [lo, hi] に収める",
  "処理": [
    "1: lo 未満なら lo、hi 超なら hi を返す",
    "2: それ以外は値を返す"
  ],
  "引数": {
    "value": "収める値",
    "lo": "下限",
    "hi": "上限"
  },
  "戻り値": {
    "clamped": "収めた値"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
double clamp_unit(const double value, const double lo, const double hi) {
    return std::clamp(value, lo, hi);
}

} // namespace

/*
{
  "責務": "DebtBankObjective の構築: 提案の供給元を保持する",
  "引数": {
    "provider": "借金の提案を求める関数"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
DebtBankObjective::DebtBankObjective(DebtProposalProvider provider) : provider_(std::move(provider)) {}

/*
{
  "責務": "evaluate: 候補1手を銀行の観点で評価する",
  "処理": [
    "1: episode が DebtLedgerState でなければ情報なしの結果を返す",
    "2: 既存の未返済残高の減点を求める",
    "3: 提案があれば借金の候補を作り preview で判定する",
    "4: 承認された採算の合計から減点を引き score_scale で割る",
    "5: 承認された借金の信用度の平均を信頼度にする",
    "6: 結果を検査して返す"
  ],
  "引数": {
    "candidate": "候補の文脈",
    "episode": "対局状態（変更しない）"
  },
  "戻り値": {
    "result": "score・confidence・metrics を持つ評価結果"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "結果が範囲外なら invalid_argument"
  ]
}
*/
ObjectiveResult DebtBankObjective::evaluate(const CandidateContext& candidate, const EpisodeState& episode) const {
    const auto* ledger = dynamic_cast<const DebtLedgerState*>(&episode);
    ObjectiveResult result;
    if (ledger == nullptr) {
        validate_objective_result(result);
        return result;
    }

    const DebtBankConfig& config = ledger->config;
    const double existing = ledger->total_outstanding();
    const double existing_penalty = existing * config.existing_penalty_per_unit;

    double principal = 0.0;
    double interest = 0.0;
    double expected = 0.0;
    double loan_value = 0.0;
    double credit_sum = 0.0;
    int approved = 0;
    int rejected = 0;

    const std::optional<DebtProposal> proposal = provider_ ? provider_(candidate) : std::nullopt;
    if (proposal.has_value()) {
        const std::vector<DebtEntry> requests = detect_debts(*proposal, ledger->ply, config);
        const std::vector<LoanDecision> decisions = ledger->preview_loans(requests);
        for (std::size_t i = 0; i < requests.size(); ++i) {
            const LoanDecision& decision = decisions[i];
            if (!decision.approved) {
                ++rejected;
                continue;
            }
            ++approved;
            principal += requests[i].principal;
            interest += decision.interest;
            expected += requests[i].plan.expected_repayment;
            loan_value += decision.loan_value;
            credit_sum += decision.credit_score;
        }
    }

    // 承認された採算から既存の未返済残高の減点を引き、[-1,1] に収める
    result.score = clamp_unit((loan_value - existing_penalty) / config.score_scale, -1.0, 1.0);
    if (approved > 0)
        result.confidence = clamp_unit(credit_sum / static_cast<double>(approved), 0.0, 1.0);
    result.metrics = {
        {"existing_outstanding", existing},
        {"principal", principal},
        {"expected_repayment", expected},
        {"interest", interest},
        {"loan_value", loan_value},
        {"approved", static_cast<double>(approved)},
        {"rejected", static_cast<double>(rejected)},
    };
    validate_objective_result(result);
    return result;
}

} // namespace kadoka::specialty
