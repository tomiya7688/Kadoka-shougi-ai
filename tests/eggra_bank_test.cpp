// エッグラ銀行（Issue #389）の純粋部分の試験。利率・必要返済額・状態・返済配分・与信・銀行スコアを確かめる。

#include "kadoka/eggra_bank/debt_ledger.hpp"
#include "kadoka/eggra_bank/debt_model.hpp"
#include "kadoka/eggra_bank/loan_policy.hpp"
#include "kadoka/eggra_bank/pure_registry.hpp"
#include "kadoka/eggra_bank/telemetry.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::eggra_bank;

int g_failures = 0;

// 条件が偽なら失敗を数えて表示する。
void check(bool ok, const char* expr, int line) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL line " << line << ": " << expr << "\n";
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

// 浮動小数点の比較（許容誤差 1e-9）。
bool near(double a, double b) {
    return std::fabs(a - b) < 1e-9;
}

// 関数が invalid_argument を投げたかを返す。
template <typename F> bool throws_invalid(F f) {
    try {
        f();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

// 返済計画を作る補助関数。
RepaymentPlan make_plan(RepaymentSource source, double expected, int maturity, double confidence) {
    RepaymentPlan plan;
    plan.source = source;
    plan.expected_repayment = expected;
    plan.expected_maturity = maturity;
    plan.confidence = confidence;
    return plan;
}

// 利率の既定値と名前が仕様どおりかを確かめる。
void test_rates_and_names() {
    CHECK(near(default_interest_rate(DebtType::Material), 0.08));
    CHECK(near(default_interest_rate(DebtType::Tempo), 0.12));
    CHECK(near(default_interest_rate(DebtType::KingSafety), 0.25));
    CHECK(near(default_interest_rate(DebtType::Space), 0.05));
    CHECK(near(default_interest_rate(DebtType::Mobility), 0.10));
    CHECK(near(default_interest_rate(DebtType::Structure), 0.10));
    CHECK(near(default_interest_rate(DebtType::Initiative), 0.10));
    CHECK(to_string(DebtType::Space) == "Space");
    CHECK(to_string(DebtStatus::Delinquent) == "Delinquent");
}

// 単利の必要返済額と発行前の扱いを確かめる。
void test_required_repayment() {
    // 8.0 * (1 + 0.08 * (20 - 10)) = 14.4
    CHECK(near(required_repayment(8.0, 0.08, 10, 20), 14.4));
    // 発行前の手数では利息を発生させない
    CHECK(near(required_repayment(8.0, 0.08, 10, 5), 8.0));
    CHECK(throws_invalid([] { (void)required_repayment(0.0, 0.08, 10, 20); }));
    CHECK(throws_invalid([] { (void)required_repayment(8.0, -0.1, 10, 20); }));
    CHECK(throws_invalid([] { (void)required_repayment(8.0, 0.08, -1, 20); }));
}

// 確信度・危険度・信用度の計算と範囲外の拒否を確かめる。
void test_risk_and_credit() {
    CHECK(near(default_risk_from_confidence(0.7), 0.3));
    CHECK(throws_invalid([] { (void)default_risk_from_confidence(1.2); }));
    // 信用度 = 0.8 * 10 / 20.8
    const RepaymentPlan plan = make_plan(RepaymentSource::MaterialRecovery, 10.0, 30, 0.8);
    CHECK(near(credit_score(plan, 20.8), 0.8 * 10.0 / 20.8));
    CHECK(throws_invalid([&] { (void)credit_score(plan, 0.0); }));
    // 満期が発行手数と同じなら計画として不正
    CHECK(throws_invalid([] { validate_plan(make_plan(RepaymentSource::MaterialRecovery, 1.0, 5, 0.5), 5); }));
}

// 状態の遷移（未返済・期限超過・債務不履行・完済）を確かめる。
void test_status_transitions() {
    DebtLedger ledger;
    // 8.0 を 10 手に発行、満期 30、猶予 4 手（既定値）
    const DebtId id =
        ledger.issue(DebtType::Material, 8.0, 10, make_plan(RepaymentSource::MaterialRecovery, 10.0, 30, 0.8));
    CHECK(id == 1);
    CHECK(ledger.status(id, 29) == DebtStatus::Open);
    CHECK(ledger.status(id, 30) == DebtStatus::Delinquent);
    CHECK(ledger.status(id, 34) == DebtStatus::Delinquent);
    CHECK(ledger.status(id, 35) == DebtStatus::Default);
    // 満期時の残高 8 * (1 + 0.08 * 20) = 20.8
    CHECK(near(ledger.outstanding(id, 30), 20.8));
    // 残高を全額返済すると完済になる
    const auto allocations = ledger.repay(20.8, 30);
    CHECK(allocations.size() == 1);
    CHECK(ledger.status(id, 30) == DebtStatus::Closed);
    CHECK(near(ledger.outstanding(id, 30), 0.0));
    // 完済した債務は後の手数でも利息が付かない
    CHECK(ledger.status(id, 40) == DebtStatus::Closed);
    CHECK(near(ledger.total_outstanding(40), 0.0));
    CHECK(throws_invalid([&] { (void)ledger.status(99, 30); }));
}

// 破綻の明示と未返済件数の上限を確かめる。
void test_default_and_limit() {
    DebtLedger ledger(LedgerConfig{1, 4});
    const DebtId id =
        ledger.issue(DebtType::Tempo, 1.0, 10, make_plan(RepaymentSource::InitiativeConversion, 2.0, 30, 0.9));
    // 上限 1 のため2件目は発行できない
    CHECK(throws_invalid([&] {
        (void)ledger.issue(DebtType::Tempo, 1.0, 10, make_plan(RepaymentSource::InitiativeConversion, 2.0, 30, 0.9));
    }));
    ledger.mark_default(id);
    CHECK(ledger.status(id, 11) == DebtStatus::Default);
    // 破綻でも残高は残り、未返済件数には数えない
    CHECK(near(ledger.total_outstanding(11), 1.0 * (1.0 + 0.12)));
    CHECK(ledger.open_count(11) == 0);
    CHECK(throws_invalid([] {
        DebtLedger other;
        other.mark_default(7);
    }));
}

// 返済の配分が利率の高い順、同じなら古い順で決定的に行われ、合計を超えないことを確かめる。
void test_repayment_allocation() {
    DebtLedger ledger;
    const DebtId material =
        ledger.issue(DebtType::Material, 8.0, 10, make_plan(RepaymentSource::MaterialRecovery, 10.0, 30, 0.8));
    const DebtId king =
        ledger.issue(DebtType::KingSafety, 2.0, 10, make_plan(RepaymentSource::KingAttackGain, 6.0, 24, 0.9));
    // 12 手時点の残高: 駒損 8 * 1.16 = 9.28、玉 2 * 1.5 = 3.0
    CHECK(near(ledger.outstanding(material, 12), 9.28));
    CHECK(near(ledger.outstanding(king, 12), 3.0));

    const auto first = ledger.repay(4.0, 12);
    // 利率の高い玉の債務を先に完済し、残りを駒損へ回す
    CHECK(first.size() == 2);
    CHECK(first.size() == 2 && first[0].id == king && near(first[0].amount, 3.0));
    CHECK(first.size() == 2 && first[1].id == material && near(first[1].amount, 1.0));
    CHECK(ledger.status(king, 12) == DebtStatus::Closed);
    CHECK(near(ledger.outstanding(material, 12), 8.28));
    CHECK(throws_invalid([&] { (void)ledger.repay(-1.0, 12); }));

    // 同じ利率の債務は発行の古い順に返済する
    const DebtId later =
        ledger.issue(DebtType::Material, 2.0, 12, make_plan(RepaymentSource::MaterialRecovery, 3.0, 40, 0.8));
    const auto second = ledger.repay(0.5, 12);
    CHECK(second.size() == 1);
    CHECK(second.size() == 1 && second[0].id == material && near(second[0].amount, 0.5));
    CHECK(near(ledger.outstanding(later, 12), 2.0));
}

// 集計（残高の合計・件数・平均利率）を確かめる。
void test_summary() {
    DebtLedger ledger;
    ledger.issue(DebtType::Material, 8.0, 10, make_plan(RepaymentSource::MaterialRecovery, 10.0, 30, 0.8));
    ledger.issue(DebtType::KingSafety, 2.0, 10, make_plan(RepaymentSource::KingAttackGain, 6.0, 24, 0.9));
    const LedgerSummary summary = ledger.summarize(10);
    CHECK(near(summary.total_outstanding, 10.0));
    CHECK(summary.open_count == 2);
    CHECK(summary.closed_count == 0);
    CHECK(near(summary.average_interest, (0.08 + 0.25) / 2.0));
    CHECK(near(ledger.total_outstanding(10), 10.0));
}

// 与信の承認を確かめる。判定は帳簿を変えず、commit_loan だけが発行する。
void test_loan_approval_and_preview() {
    DebtLedger ledger;
    const LoanPolicy policy{};
    LoanRequest request;
    request.type = DebtType::Material;
    request.principal = 8.0;
    request.issued_ply = 10;
    request.plan = make_plan(RepaymentSource::MaterialRecovery, 30.0, 30, 0.9);

    // 試算では帳簿が変わらない
    const LoanDecision preview = evaluate_loan(ledger, request, policy);
    CHECK(preview.approved);
    CHECK(preview.reason == LoanReason::Approved);
    CHECK(preview.id == 0);
    CHECK(ledger.entries().empty());
    CHECK(near(preview.required_repayment, 20.8));
    CHECK(near(preview.interest, 12.8));
    // 採算 = 30 - 8 - 12.8 - 0.1 * 8 = 8.4
    CHECK(near(preview.loan_value, 8.4));

    // 採用された時だけ発行する
    const LoanDecision committed = commit_loan(ledger, request, policy);
    CHECK(committed.approved);
    CHECK(committed.id == 1);
    CHECK(ledger.entries().size() == 1);
}

// 与信の不承認理由（件数・残高・危険・返済能力）を確かめ、不承認なら帳簿を変えないことを確かめる。
void test_loan_rejections() {
    const LoanPolicy policy{};
    const RepaymentPlan good = make_plan(RepaymentSource::MaterialRecovery, 30.0, 30, 0.9);

    // 件数の上限
    DebtLedger limited(LedgerConfig{1, 4});
    limited.issue(DebtType::Material, 1.0, 10, make_plan(RepaymentSource::MaterialRecovery, 5.0, 30, 0.9));
    LoanRequest request{DebtType::Material, 1.0, 10, good};
    CHECK(evaluate_loan(limited, request, policy).reason == LoanReason::TooManyOpenDebts);

    // 残高の上限（既定値 8.0 を超える）
    DebtLedger empty;
    LoanRequest large{DebtType::Material, 9.0, 10, good};
    CHECK(evaluate_loan(empty, large, policy).reason == LoanReason::CreditLimitExceeded);

    // 危険の上限（確信度 0.4 は危険 0.6 で既定値 0.5 を超える）
    LoanRequest risky{DebtType::Material, 8.0, 10, make_plan(RepaymentSource::MaterialRecovery, 30.0, 30, 0.4)};
    CHECK(evaluate_loan(empty, risky, policy).reason == LoanReason::HighDefaultRisk);

    // 返済能力の下限（0.9 * 10 / 20.8 は既定値 0.5 未満）
    LoanRequest weak{DebtType::Material, 8.0, 10, make_plan(RepaymentSource::MaterialRecovery, 10.0, 30, 0.9)};
    CHECK(evaluate_loan(empty, weak, policy).reason == LoanReason::LowCredit);

    // 不承認の commit は帳簿を変えず、id は 0 のまま
    DebtLedger ledger;
    const LoanDecision rejected = commit_loan(ledger, weak, policy);
    CHECK(!rejected.approved);
    CHECK(rejected.id == 0);
    CHECK(ledger.entries().empty());

    // 方針の範囲外は拒否する
    LoanPolicy bad_policy{};
    bad_policy.max_default_risk = 1.5;
    CHECK(throws_invalid([&] { (void)evaluate_loan(empty, request, bad_policy); }));
}

// 銀行スコアの許容ボーナスの上限、承認時だけの危険の計上、既存残高のペナルティを確かめる。
void test_bank_score() {
    const LoanPolicy policy{};
    DebtLedger empty;

    // 承認された申込み: 採算 8.4 * 0.5 = 4.2 は上限 2.0 に丸められ、危険 0.1 を引く
    LoanRequest approved_request{DebtType::Material, 8.0, 10,
                                 make_plan(RepaymentSource::MaterialRecovery, 30.0, 30, 0.9)};
    const LoanDecision approved = evaluate_loan(empty, approved_request, policy);
    CHECK(near(bank_score(1.0, approved, 0.0, policy), 1.0 + 2.0 - 0.1));
    CHECK(near(bank_score(1.0, approved, 10.0, policy), 1.0 + 2.0 - 1.0 - 0.1));

    // 不承認の申込み: 採算が正でもボーナスも危険も計上せず、既存残高のペナルティだけを引く
    LoanRequest rejected_request{DebtType::Material, 8.0, 10,
                                 make_plan(RepaymentSource::MaterialRecovery, 30.0, 30, 0.4)};
    const LoanDecision rejected = evaluate_loan(empty, rejected_request, policy);
    CHECK(!rejected.approved);
    CHECK(rejected.loan_value > 0.0);
    CHECK(near(bank_score(1.0, rejected, 10.0, policy), 1.0 - 1.0));

    CHECK(throws_invalid([&] { (void)bank_score(std::nan(""), approved, 0.0, policy); }));
    CHECK(throws_invalid([&] { (void)bank_score(1.0, approved, -1.0, policy); }));
}

// 種類を限った返済、Pure/Reference、telemetry の行を確かめる。
void test_type_repay_pure_telemetry() {
    DebtLedger ledger;
    ledger.issue(DebtType::Material, 2.0, 1, make_plan(RepaymentSource::MaterialRecovery, 3.0, 9, 0.8));
    ledger.issue(DebtType::KingSafety, 1.0, 1, make_plan(RepaymentSource::KingAttackGain, 3.0, 9, 0.8));
    const auto parts = ledger.repay_type(DebtType::Material, 5.0, 1);
    CHECK(parts.size() == 1 && parts[0].id == 1 && near(parts[0].amount, 2.0));
    CHECK(near(ledger.total_outstanding(1), 1.0));

    PureInput input;
    input.request = {DebtType::Material, 8.0, 10, make_plan(RepaymentSource::MaterialRecovery, 30.0, 30, 0.9)};
    input.ply = 20;
    input.base_value = 1.0;
    const double expected[] = {8.0, 14.4, 27.0, 12.8, 0.1, 1.0, 2.9};
    for (std::size_t i = 0; i < kPureReferenceIds.size(); ++i) {
        CHECK(near(evaluate_pure(kPureReferenceIds[i], input), expected[i]));
    }
    CHECK(throws_invalid([&] { (void)evaluate_pure("unknown", input); }));

    BankEvent event;
    const std::string line = event_to_json_line(event);
    CHECK(line.find("\"schema\":\"eggra_bank_telemetry_v1\",\"event\":\"LOAN_ISSUED\"") != std::string::npos);
    event.amount = std::nan("");
    CHECK(throws_invalid([&] { (void)event_to_json_line(event); }));
}

} // namespace

int main() {
    test_rates_and_names();
    test_required_repayment();
    test_risk_and_credit();
    test_status_transitions();
    test_default_and_limit();
    test_repayment_allocation();
    test_summary();
    test_loan_approval_and_preview();
    test_loan_rejections();
    test_bank_score();
    test_type_repay_pure_telemetry();
    if (g_failures != 0) {
        std::cerr << g_failures << " 件の検査が失敗しました\n";
        return 1;
    }
    std::cout << "eggra_bank_test: すべての検査が成功しました\n";
    return 0;
}
