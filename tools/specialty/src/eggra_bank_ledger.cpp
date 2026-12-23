#include "kadoka/specialty/eggra_bank_ledger.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::specialty {
namespace {

// 残額をゼロとみなす許容誤差（仮の値。#389）
constexpr double kOutstandingEpsilon = 1e-9;

// {
//   責務: [is_open_status: 借金が未返済（Open または Delinquent）かを判定する],
//   処理: [1: Open または Delinquent なら true を返す] [2: それ以外は false を返す],
//   引数: [status: 借金の状態],
//   戻り値: [未返済なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_open_status(const DebtStatus status) {
    return status == DebtStatus::Open || status == DebtStatus::Delinquent;
}

// {
//   責務: [is_unit_interval: 値が 0 以上 1 以下の有限値かを判定する],
//   処理: [1: 有限かを見る] [2: 0 以上 1 以下かを見る],
//   引数: [value: 判定する値],
//   戻り値: [範囲内なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

} // namespace

// {
//   責務: [on_game_start: 対局の開始局面で台帳を空にし手数を0にする],
//   引数: [なし（開始局面の内容は使わない）],
//   戻り値: [なし],
//   副作用: [entries・ply・next_id を初期化する],
//   エラー: [なし]
// }
void DebtLedgerV0::on_game_start(const shogi::Position&) {
    entries.clear();
    ply = 0;
    next_id = 1;
}

// {
//   責務: [on_transition: 採用された着手の後に手数を進め、期限と状態を更新する],
//   処理: [1: 手数を1つ進める] [2: 残額0の借金を Closed にする] [3: 期限到来かつ残額ありを Delinquent にする] [4: 猶予を過ぎた残額ありを Default にする],
//   引数: [before: 指す前の局面（使わない）] [move: 採用された指し手（使わない）] [after: 指した後の局面（使わない）],
//   戻り値: [なし],
//   副作用: [ply と各借金の status を書き換える],
//   エラー: [なし]
// }
void DebtLedgerV0::on_transition(const shogi::Position&, shogi::Move, const shogi::Position&) {
    ++ply;
    for (DebtEntry& debt : entries) {
        if (!is_open_status(debt.status))
            continue;
        if (debt.outstanding <= kOutstandingEpsilon) {
            debt.outstanding = 0.0;
            debt.status = DebtStatus::Closed;
            continue;
        }
        // 期限を過ぎ、猶予も過ぎた残額ありは Default。期限到来時点は Delinquent（猶予は仮の値。#389）
        if (ply > debt.maturity_ply + config.default_grace_plies)
            debt.status = DebtStatus::Default;
        else if (ply >= debt.maturity_ply)
            debt.status = DebtStatus::Delinquent;
    }
}

// {
//   責務: [can_issue: 借金を発行できるかを、台帳を変えずに判定する（候補の試算評価に使う）],
//   処理: [1: 件数上限を超えないかを見る] [2: 未返済残額の合計に元本を足して上限を超えないかを見る],
//   引数: [principal: 新規の元本],
//   戻り値: [発行できれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool DebtLedgerV0::can_issue(const double principal) const {
    if (open_count() >= config.max_open_debts)
        return false;
    return total_outstanding() + principal <= config.credit_limit + kOutstandingEpsilon;
}

// {
//   責務: [issue_debt: 採用された着手について借金を1件発行し台帳へ記録する],
//   処理: [1: 元本・確度・危険度・期限を検査する] [2: 発行可否（can_issue）を確かめる] [3: 利率を種類ごとの設定から決めて記録する] [4: 番号を払い出す],
//   引数: [type: 借金の種類] [principal: 元本（0より大きい）] [plan: 返済計画] [default_risk: 発行時の Default 危険度（0〜1）],
//   戻り値: [発行した借金の番号。発行できなければ std::nullopt],
//   副作用: [entries と next_id を書き換える],
//   エラー: [元本・確度・危険度が範囲外、または計画の期限が発行手数以下なら invalid_argument]
// }
std::optional<std::uint32_t> DebtLedgerV0::issue_debt(const DebtType type, const double principal,
                                                      const RepaymentPlan& plan, const double default_risk) {
    if (!std::isfinite(principal) || principal <= 0.0)
        throw std::invalid_argument("principal must be a finite positive value");
    if (!is_unit_interval(plan.confidence) || !is_unit_interval(default_risk))
        throw std::invalid_argument("confidence and default_risk must be in [0, 1]");
    if (!std::isfinite(plan.expected_repayment) || plan.expected_repayment < 0.0)
        throw std::invalid_argument("expected_repayment must be a finite non-negative value");
    if (plan.expected_maturity_ply <= ply)
        throw std::invalid_argument("expected_maturity_ply must be after the issuing ply");
    if (!can_issue(principal))
        return std::nullopt;

    DebtEntry debt;
    debt.id = next_id;
    debt.type = type;
    debt.principal = principal;
    // 利率は種類ごとの設定から決める（仮の値。#389）
    debt.interest_rate = config.interest_rates[static_cast<std::size_t>(type)];
    debt.issued_ply = ply;
    debt.maturity_ply = plan.expected_maturity_ply;
    debt.outstanding = principal;
    debt.default_risk = default_risk;
    debt.plan = plan;
    debt.status = DebtStatus::Open;
    entries.push_back(debt);
    ++next_id;
    return debt.id;
}

// {
//   責務: [apply_repayment: 返済額を未返済の借金へ古い順に配分して減らす（決定論的な配分）],
//   処理: [1: 未返済（Open または Delinquent）を発行順（古い順）に見る] [2: 残額を先頭から減らす] [3: 残額0になった借金を Closed にする],
//   引数: [amount: 返済額（0以上）],
//   戻り値: [実際に配分した額],
//   副作用: [entries の outstanding と status を書き換える],
//   エラー: [amount が負または有限でなければ invalid_argument]
// }
double DebtLedgerV0::apply_repayment(const double amount) {
    if (!std::isfinite(amount) || amount < 0.0)
        throw std::invalid_argument("amount must be a finite non-negative value");

    double remaining = amount;
    double applied = 0.0;
    for (DebtEntry& debt : entries) {
        if (remaining <= 0.0)
            break;
        if (!is_open_status(debt.status))
            continue;
        const double take = std::min(remaining, debt.outstanding);
        debt.outstanding -= take;
        remaining -= take;
        applied += take;
        if (debt.outstanding <= kOutstandingEpsilon) {
            debt.outstanding = 0.0;
            debt.status = DebtStatus::Closed;
        }
    }
    return applied;
}

// {
//   責務: [total_outstanding: 未返済残額の合計（Open と Delinquent）を返す],
//   引数: [なし],
//   戻り値: [未返済残額の合計],
//   副作用: [なし],
//   エラー: [なし]
// }
double DebtLedgerV0::total_outstanding() const {
    double total = 0.0;
    for (const DebtEntry& debt : entries) {
        if (is_open_status(debt.status))
            total += debt.outstanding;
    }
    return total;
}

// {
//   責務: [open_count: 未返済（Open または Delinquent）の件数を返す],
//   引数: [なし],
//   戻り値: [未返済の件数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t DebtLedgerV0::open_count() const {
    return static_cast<std::size_t>(std::count_if(entries.begin(), entries.end(),
                                                  [](const DebtEntry& debt) { return is_open_status(debt.status); }));
}

// {
//   責務: [required_repayment: 時点 now_ply における必要な返済額（元本 × (1 + 利率 × 経過手数)）を返す],
//   処理: [1: 経過手数を発行手数から求める（負にならない）] [2: 元本・利率・経過から必要額を求める],
//   引数: [debt: 借金] [now_ply: 現在の手数],
//   戻り値: [必要な返済額],
//   副作用: [なし],
//   エラー: [なし]
// }
double required_repayment(const DebtEntry& debt, const std::uint32_t now_ply) {
    const std::uint32_t elapsed = now_ply >= debt.issued_ply ? now_ply - debt.issued_ply : 0;
    return debt.principal * (1.0 + debt.interest_rate * static_cast<double>(elapsed));
}

// {
//   責務: [credit_score: 返済能力（確度 × 見込み返済額 ÷ 必要返済額）を返す],
//   処理: [1: 必要返済額が0以下なら 0 を返す] [2: 確度 × 見込み返済額 ÷ 必要返済額 を返す],
//   引数: [confidence: 返済の確度] [expected_repayment: 見込み返済額] [required: 必要返済額],
//   戻り値: [信用度（0以上）],
//   副作用: [なし],
//   エラー: [なし]
// }
double credit_score(const double confidence, const double expected_repayment, const double required) {
    if (required <= 0.0)
        return 0.0;
    return confidence * expected_repayment / required;
}

// {
//   責務: [loan_value: 新規融資の採算（見込み返済 − 元本 − 利息 − Default 罰則）を返す],
//   処理: [1: 利息を 元本 × 利率 × 期間 で求める] [2: 見込み返済から元本・利息・罰則を引く],
//   引数: [plan: 返済計画] [principal: 元本] [interest_rate: 単利率] [issued_ply: 発行手数] [default_penalty: Default 罰則],
//   戻り値: [採算値],
//   副作用: [なし],
//   エラー: [なし]
// }
double loan_value(const RepaymentPlan& plan, const double principal, const double interest_rate,
                  const std::uint32_t issued_ply, const double default_penalty) {
    const std::uint32_t term = plan.expected_maturity_ply >= issued_ply ? plan.expected_maturity_ply - issued_ply : 0;
    const double interest = principal * interest_rate * static_cast<double>(term);
    return plan.expected_repayment - principal - interest - default_penalty;
}

// {
//   責務: [approve_loan: 新規融資を承認するかを判定する（信用度の下限と Default 危険度の上限を両方満たすこと）],
//   処理: [1: 信用度が min_credit 以上かを見る] [2: Default 危険度が max_default 以下かを見る] [3: 両方満たせば承認する],
//   引数: [score: 信用度] [default_risk: Default 危険度] [config: 銀行の設定値],
//   戻り値: [承認なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool approve_loan(const double score, const double default_risk, const BankConfigV0& config) {
    return score >= config.min_credit && default_risk <= config.max_default;
}

// {
//   責務: [bank_score: 銀行スコア（基礎値 + 融資の採算 − 既存残額の控除 − 新規 Default 危険度の控除）を返す],
//   処理: [1: 基礎値に融資の採算を足す] [2: 既存の未返済残額に既存控除の重みを掛けて引く] [3: 新規の Default 危険度に重みを掛けて引く],
//   引数: [base_value: 基礎値] [expected_loan_profit: 融資の採算] [existing_outstanding: 既存の未返済残額] [new_default_risk: 新規の Default 危険度] [config: 銀行の設定値],
//   戻り値: [銀行スコア],
//   副作用: [なし],
//   エラー: [なし]
// }
double bank_score(const double base_value, const double expected_loan_profit, const double existing_outstanding,
                  const double new_default_risk, const BankConfigV0& config) {
    return base_value + expected_loan_profit - config.existing_debt_penalty * existing_outstanding -
           config.default_risk_weight * new_default_risk;
}

} // namespace kadoka::specialty
