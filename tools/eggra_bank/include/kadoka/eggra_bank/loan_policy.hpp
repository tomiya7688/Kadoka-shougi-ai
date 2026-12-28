#pragma once

// エッグラ銀行（Issue #389）の与信判定・採算・銀行スコアを提供する。候補の試算は帳簿を変えず、採用された着手だけ commit_loan で発行する。
// 依存: kadoka_shogi_eggra_bank（debt_model・debt_ledger）。標準ライブラリのみ。

#include "kadoka/eggra_bank/debt_ledger.hpp"
#include "kadoka/eggra_bank/debt_model.hpp"

namespace kadoka::eggra_bank {

/*
{
  "責務": { "LoanPolicy": "与信の上限・危険の上限・採算の係数を保持する" },
  "フィールド": {
    "min_credit": "承認に必要な返済能力の下限（既定値 0.5、#389）",
    "max_default_risk": "承認できる債務不履行の危険度の上限（既定値 0.5、#389）",
    "credit_limit": "全債務の残高の合計の上限（既定値 8.0、#389）",
    "default_penalty_ratio": "債務不履行の危険度に掛ける元本の係数（既定値 1.0、#389）",
    "tolerance_weight": "採算から銀行スコアの許容ボーナスへ換算する係数（既定値 0.5、#389）",
    "tolerance_bonus_cap": "許容ボーナスの上限（既定値 2.0、#389）",
    "existing_debt_weight": "既存の未返済残高に掛けるペナルティの係数（既定値 0.1、#389）",
    "max_refinance_depth": "再融資の連鎖の長さの上限。新規債務の連鎖がこれを超える申込みは不承認（既定値 2、#389 仮）"
  },
  "補足": [
    "credit_limit の既定値は Issue #389 の帳簿例（角損 8.0）の桁に合わせた（#389）",
    "max_refinance_depth の既定値 2 は仮の値で、対局評価で較正する（#389）",
    "その他の既定値は v0 の初期値であり、対局評価で較正する（#389）"
  ]
}
*/
struct LoanPolicy {
    double min_credit = 0.5;            // 既定値（#389）
    double max_default_risk = 0.5;      // 既定値（#389）
    double credit_limit = 8.0;          // 既定値（#389）
    double default_penalty_ratio = 1.0; // 既定値（#389）
    double tolerance_weight = 0.5;      // 既定値（#389）
    double tolerance_bonus_cap = 2.0;   // 既定値（#389）
    double existing_debt_weight = 0.1;  // 既定値（#389）
    int max_refinance_depth = 2;        // 既定値 2（#389 仮）
};

/*
{
  "責務": { "LoanReason": "与信判定の結果の理由（承認、件数の上限、残高の上限、危険の上限、返済能力の不足、再融資の連鎖の上限）を表す" },
  "補足": ["判定順は件数・残高・危険・返済能力・再融資の連鎖の順。最初に満たさない条件を理由にする"]
}
*/
enum class LoanReason {
    Approved,
    TooManyOpenDebts,
    CreditLimitExceeded,
    HighDefaultRisk,
    LowCredit,
    RefinanceLimitExceeded
};

/*
{
  "責務": { "LoanRequest": "候補手が新規に作る債務の申込みを保持する" },
  "フィールド": {
    "type": "債務の種類",
    "principal": "元本（正の有限値）",
    "issued_ply": "発行する手数",
    "plan": "返済計画",
    "refinance_of": "この申込みで返済に充てる旧債務の識別子の列（空なら新規の融資。重複と未知の識別子は不可）"
  }
}
*/
struct LoanRequest {
    DebtType type = DebtType::Material;
    double principal = 0.0;
    int issued_ply = 0;
    RepaymentPlan plan{};
    std::vector<DebtId> refinance_of{};
};

/*
{
  "責務": { "LoanDecision": "与信判定と採算の結果を保持する" },
  "フィールド": {
    "approved": "承認されたかどうか",
    "reason": "判定の理由",
    "interest": "満期までの利息（必要返済額から元本を引いた値）",
    "required_repayment": "満期時点の必要返済額",
    "credit_score": "返済能力",
    "default_risk": "債務不履行の危険度",
    "loan_value": "採算 ExpectedRepayment - Principal - Interest - DefaultPenalty",
    "id": "発行された債務の識別子（承認されて発行した時だけ 0 でない）"
  },
  "補足": ["loan_value は返済予定額を含むため、BaseValue へ直接足さない（bank_score で上限付きに換算する）"]
}
*/
struct LoanDecision {
    bool approved = false;
    LoanReason reason = LoanReason::LowCredit;
    double interest = 0.0;
    double required_repayment = 0.0;
    double credit_score = 0.0;
    double default_risk = 0.0;
    double loan_value = 0.0;
    DebtId id = 0;
};

/*
{
  "責務": { "evaluate_loan": "候補手の債務申込みを帳簿を変えずに判定し、採算を求める（candidate preview）" },
  "処理": [
    "方針の値を検査する",
    "返済計画と元本から満期時点の必要返済額・利息・信用度・危険度・採算を求める",
    "refinance_of の各旧債務の連鎖の深さから新規の連鎖の長さを求め、未知の識別子や重複を拒否する",
    "件数の上限、残高の上限、危険の上限、返済能力の下限、再融資の連鎖の上限の順に判定する"
  ],
  "引数": {
    "ledger": "現在の帳簿（変更しない）",
    "request": "債務の申込み",
    "policy": "与信の方針"
  },
  "戻り値": { "decision": "判定結果（id は 0）" },
  "副作用": {},
  "エラー": { "invalid_argument": "申込みや方針の値が範囲外、refinance_of の未知の識別子や重複" }
}
*/
LoanDecision evaluate_loan(const DebtLedger& ledger, const LoanRequest& request, const LoanPolicy& policy);

/*
{
  "責務": { "commit_loan": "採用された着手の債務申込みを判定し、承認された時だけ帳簿へ発行する" },
  "処理": [
    "evaluate_loan で判定する",
    "承認されていれば帳簿へ発行し、識別子を結果へ入れる",
    "承認されて refinance_of があれば、新規債務の由来として各旧債務を記録する"
  ],
  "引数": {
    "ledger": "発行先の帳簿（承認時だけ変更する）",
    "request": "債務の申込み",
    "policy": "与信の方針"
  },
  "戻り値": { "decision": "判定結果（承認時は発行された id を含む）" },
  "副作用": { "ledger": "承認された時だけ債務を1件発行する" },
  "エラー": { "invalid_argument": "申込みや方針の値が範囲外、または発行時の上限超過" }
}
*/
LoanDecision commit_loan(DebtLedger& ledger, const LoanRequest& request, const LoanPolicy& policy);

/*
{
  "責務": { "bank_score": "銀行スコアを BaseValue + 許容ボーナス - 既存残高のペナルティ - 新規の危険 で求める" },
  "処理": [
    "方針と入力の値を検査する",
    "承認された時だけ、採算に係数を掛けて上限付きの許容ボーナスを求める",
    "承認された時だけ新規の債務不履行の危険度を引く",
    "既存の未返済残高に係数を掛けたペナルティを引く"
  ],
  "引数": {
    "base_value": "探索の基準評価（BaseValue）",
    "decision": "与信判定の結果",
    "existing_outstanding": "判定時点の既存の残高の合計",
    "policy": "与信の方針"
  },
  "戻り値": { "score": "銀行スコア" },
  "副作用": {},
  "エラー": { "invalid_argument": "基準評価が有限でない、残高が負、または方針の値が範囲外" },
  "補足": ["許容ボーナスは上限付きのため、採算の見込みが大きくても評価を際限なく押し上げない"]
}
*/
double bank_score(double base_value, const LoanDecision& decision, double existing_outstanding,
                  const LoanPolicy& policy);

} // namespace kadoka::eggra_bank
