#pragma once

// エッグラ銀行（Issue #389）の Pure/Reference 参照実装を機械名で登録する。
// 依存: kadoka_shogi_eggra_bank（debt_ledger・loan_policy）。

#include "kadoka/eggra_bank/loan_policy.hpp"

#include <array>
#include <string_view>

namespace kadoka::eggra_bank {

/*
{
  "責務": { "PureInput": "参照実装の共通の入力を保持する（手法ごとに必要な項目だけを使う）" },
  "フィールド": {
    "request": "債務の申込み（種類・元本・発行手数・返済計画）",
    "ply": "残高を評価する手数",
    "policy": "与信の方針",
    "base_value": "探索の基準評価",
    "existing_outstanding": "既存の残高"
  }
}
*/
struct PureInput {
    LoanRequest request{};
    int ply = 0;
    LoanPolicy policy{};
    double base_value = 0.0;
    double existing_outstanding = 0.0;
};

// Issue #389 の Pure / Reference の機械名（#317）。
inline constexpr std::array<std::string_view, 7> kPureReferenceIds{
    "pure_material_debt_v1", "pure_debt_ledger_v1",   "pure_repayment_plan_v1", "pure_interest_cost_v1",
    "pure_default_risk_v1",  "pure_loan_approval_v1", "pure_bank_score_v1"};

/*
{
  "責務": { "evaluate_pure": "機械名の参照実装で入力を1つの値にする" },
  "処理": [
    "pure_material_debt_v1 は駒損の元本（他の種類は 0）",
    "pure_debt_ledger_v1 は空の帳簿へ発行した時の ply の残高",
    "pure_repayment_plan_v1 は確信度を掛けた見込み返済額",
    "pure_interest_cost_v1 は満期までの利息",
    "pure_default_risk_v1 は債務不履行の危険度",
    "pure_loan_approval_v1 は空の帳簿での承認を 1、否認を 0",
    "pure_bank_score_v1 は銀行スコア"
  ],
  "引数": { "id": "機械名", "input": "入力" },
  "戻り値": { "value": "手法ごとの値" },
  "エラー": { "invalid_argument": "未登録の機械名、または入力が範囲外" }
}
*/
double evaluate_pure(std::string_view id, const PureInput& input);

} // namespace kadoka::eggra_bank
