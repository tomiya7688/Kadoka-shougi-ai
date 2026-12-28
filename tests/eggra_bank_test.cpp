// エッグラ銀行（Issue #389）の純粋部分の試験。利率・必要返済額・状態・返済配分・与信・銀行スコアを確かめる。

#include "kadoka/eggra_bank/debt_ledger.hpp"
#include "kadoka/eggra_bank/debt_model.hpp"
#include "kadoka/eggra_bank/debt_telemetry.hpp"
#include "kadoka/eggra_bank/loan_policy.hpp"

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

// 返済源ごとの対応表と、返済源で絞った決定的な配分を確かめる（Issue #389 の RepaymentDetector）。
void test_source_repayment() {
    CHECK(is_repayment_source_for(DebtType::Material, RepaymentSource::MaterialRecovery));
    CHECK(!is_repayment_source_for(DebtType::Material, RepaymentSource::KingAttackGain));
    CHECK(is_repayment_source_for(DebtType::Tempo, RepaymentSource::InitiativeConversion));
    CHECK(is_repayment_source_for(DebtType::Tempo, RepaymentSource::ForcedSequenceGain));
    CHECK(is_repayment_source_for(DebtType::KingSafety, RepaymentSource::KingAttackGain));
    // 仮の対応（#389）: 空間は突破、機動は成り、構造は強制手順、主導権は主導権の転換
    CHECK(is_repayment_source_for(DebtType::Space, RepaymentSource::BreakthroughGain));
    CHECK(is_repayment_source_for(DebtType::Mobility, RepaymentSource::PromotionGain));
    CHECK(is_repayment_source_for(DebtType::Structure, RepaymentSource::ForcedSequenceGain));
    CHECK(is_repayment_source_for(DebtType::Initiative, RepaymentSource::InitiativeConversion));
    // 対応しない組は返済に使わない
    CHECK(!is_repayment_source_for(DebtType::Space, RepaymentSource::MaterialRecovery));
    CHECK(!is_repayment_source_for(DebtType::Initiative, RepaymentSource::MaterialRecovery));
    CHECK(throws_invalid([] { (void)is_repayment_source_for(DebtType::Material, static_cast<RepaymentSource>(99)); }));

    DebtLedger ledger;
    const DebtId material =
        ledger.issue(DebtType::Material, 8.0, 10, make_plan(RepaymentSource::MaterialRecovery, 10.0, 30, 0.8));
    const DebtId king =
        ledger.issue(DebtType::KingSafety, 2.0, 10, make_plan(RepaymentSource::KingAttackGain, 6.0, 24, 0.9));
    // 駒の回収では玉の債務へは配分されず、駒損だけが返済される
    const auto by_material = ledger.repay_from(RepaymentSource::MaterialRecovery, 1.0, 12);
    CHECK(by_material.size() == 1);
    CHECK(by_material.size() == 1 && by_material[0].id == material && near(by_material[0].amount, 1.0));
    CHECK(near(ledger.outstanding(king, 12), 3.0));
    // 対応する債務が無い返済源は空の配分を返し、帳簿を変えない
    const auto none = ledger.repay_from(RepaymentSource::PromotionGain, 5.0, 12);
    CHECK(none.empty());
    CHECK(near(ledger.outstanding(king, 12), 3.0));
    CHECK(throws_invalid([&] { (void)ledger.repay_from(RepaymentSource::MaterialRecovery, -1.0, 12); }));
    CHECK(throws_invalid([&] { (void)ledger.repay_from(static_cast<RepaymentSource>(99), 1.0, 12); }));
    // 玉攻めの返済は玉の債務だけへ配分される
    const auto by_king = ledger.repay_from(RepaymentSource::KingAttackGain, 10.0, 12);
    CHECK(by_king.size() == 1);
    CHECK(by_king.size() == 1 && by_king[0].id == king && near(by_king[0].amount, 3.0));
    CHECK(ledger.status(king, 12) == DebtStatus::Closed);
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

// 債務イベントの記録（発行・返済・期限超過・破綻・完済）が発生順に残り、同じ状態では重複しないかを確かめる。
void test_telemetry() {
    DebtTelemetry telemetry;
    DebtLedger ledger;
    const RepaymentPlan plan = make_plan(RepaymentSource::MaterialRecovery, 10.0, 10, 0.8);
    const DebtId id = ledger.issue(DebtType::Material, 8.0, 0, plan);
    telemetry.record_issue(ledger, id);
    CHECK(telemetry.events().size() == 1);
    CHECK(telemetry.events()[0].kind == DebtEventKind::LoanIssued);
    CHECK(near(telemetry.events()[0].amount, 8.0));
    CHECK(to_string(DebtEventKind::FullyRepaid) == "FULLY_REPAID");

    // 返済は PAYMENT として配分ごとに残る
    telemetry.record_repayment(ledger.repay(3.0, 4), 4);
    CHECK(telemetry.count(DebtEventKind::Payment) == 1);
    CHECK(near(telemetry.events().back().amount, 3.0));

    // 満期後は期限超過、同じ状態の再観測では重複しない
    telemetry.observe(ledger, 11);
    CHECK(telemetry.count(DebtEventKind::Delinquent) == 1);
    telemetry.observe(ledger, 12);
    CHECK(telemetry.count(DebtEventKind::Delinquent) == 1);

    // 猶予を超えると破綻として記録される
    telemetry.observe(ledger, 15);
    CHECK(telemetry.count(DebtEventKind::Default) == 1);
    CHECK(telemetry.count(DebtEventKind::FullyRepaid) == 0);

    // 完済は FULLY_REPAID として1回だけ記録される
    DebtTelemetry paid_telemetry;
    DebtLedger paid;
    const DebtId paid_id = paid.issue(DebtType::Tempo, 2.0, 0, make_plan(RepaymentSource::PromotionGain, 3.0, 20, 0.9));
    paid_telemetry.record_issue(paid, paid_id);
    paid_telemetry.record_repayment(paid.repay(100.0, 5), 5);
    paid_telemetry.observe(paid, 5);
    paid_telemetry.observe(paid, 6);
    CHECK(paid_telemetry.count(DebtEventKind::FullyRepaid) == 1);
    CHECK(paid_telemetry.count(DebtEventKind::Delinquent) == 0);

    // 不正な入力は例外、未知の識別子も例外
    CHECK(throws_invalid([&] { telemetry.observe(ledger, -1); }));
    CHECK(throws_invalid([&] { telemetry.record_repayment({}, -1); }));
    CHECK(throws_invalid([&] { telemetry.record_issue(ledger, 999); }));
}

// 再融資の由来・連鎖の深さ・Debt spiral の判定と、テレメトリの REFINANCED・DEBT_SPIRAL を確かめる。
void test_refinance_and_spiral() {
    const RepaymentPlan plan = make_plan(RepaymentSource::MaterialRecovery, 10.0, 30, 0.8);
    // 設定の深さは 1 以上（既定値 3、#389 仮）
    CHECK(throws_invalid([] {
        DebtLedger bad(LedgerConfig{8, 4, 0});
        (void)bad;
    }));
    DebtLedger ledger;
    CHECK(ledger.config().debt_spiral_depth == 3);

    const DebtId a = ledger.issue(DebtType::Material, 8.0, 10, plan);
    const DebtId b = ledger.issue(DebtType::Material, 2.0, 12, plan);
    // 由来が未記録なら空、連鎖の深さは 0、Debt spiral ではない
    CHECK(ledger.refinanced_from(b).empty());
    CHECK(ledger.refinance_depth(b) == 0);
    CHECK(!ledger.is_debt_spiral(b));

    // b は a の返済に充てられた（再融資）
    ledger.record_refinance(b, a);
    CHECK(ledger.refinanced_from(b).size() == 1 && ledger.refinanced_from(b)[0] == a);
    CHECK(ledger.refinance_depth(b) == 1);
    CHECK(!ledger.is_debt_spiral(b));
    // 同じ組の重複、旧が新以上、未知の識別子は拒否する
    CHECK(throws_invalid([&] { ledger.record_refinance(b, a); }));
    CHECK(throws_invalid([&] { ledger.record_refinance(a, b); }));
    CHECK(throws_invalid([&] { ledger.record_refinance(b, 999); }));
    CHECK(throws_invalid([&] { (void)ledger.refinanced_from(999); }));
    CHECK(throws_invalid([&] { (void)ledger.refinance_depth(999); }));

    // 連鎖: c は b の返済に、d は c の返済に充てられた。深さ 3 で Debt spiral
    const DebtId c = ledger.issue(DebtType::Material, 3.0, 14, plan);
    ledger.record_refinance(c, b);
    CHECK(ledger.refinance_depth(c) == 2);
    CHECK(!ledger.is_debt_spiral(c));
    const DebtId d = ledger.issue(DebtType::Material, 4.0, 16, plan);
    ledger.record_refinance(d, c);
    CHECK(ledger.refinance_depth(d) == 3);
    CHECK(ledger.is_debt_spiral(d));

    // 複数の旧債務からの再融資は、最も長い連鎖に 1 を足す。由来は記録順
    const DebtId e = ledger.issue(DebtType::Material, 1.0, 18, plan);
    ledger.record_refinance(e, a);
    ledger.record_refinance(e, d);
    CHECK(ledger.refinanced_from(e).size() == 2);
    CHECK(ledger.refinanced_from(e).size() == 2 && ledger.refinanced_from(e)[0] == a &&
          ledger.refinanced_from(e)[1] == d);
    CHECK(ledger.refinance_depth(e) == 4);

    // 深さの設定を 4 にすると、深さ 3 の連鎖は Debt spiral ではない（設定の境界）
    DebtLedger strict(LedgerConfig{8, 4, 4});
    const DebtId sa = strict.issue(DebtType::Material, 8.0, 10, plan);
    const DebtId sb = strict.issue(DebtType::Material, 2.0, 12, plan);
    const DebtId sc = strict.issue(DebtType::Material, 3.0, 14, plan);
    const DebtId sd = strict.issue(DebtType::Material, 4.0, 16, plan);
    strict.record_refinance(sb, sa);
    strict.record_refinance(sc, sb);
    strict.record_refinance(sd, sc);
    CHECK(strict.refinance_depth(sd) == 3 && !strict.is_debt_spiral(sd));
    CHECK(!strict.is_debt_spiral(sc));

    // テレメトリ: 旧債務ごとに REFINANCED、連鎖が深さに達すれば DEBT_SPIRAL を1件
    CHECK(to_string(DebtEventKind::Refinanced) == "REFINANCED");
    CHECK(to_string(DebtEventKind::DebtSpiral) == "DEBT_SPIRAL");
    DebtTelemetry telemetry;
    telemetry.record_refinance(ledger, b, 13);
    CHECK(telemetry.count(DebtEventKind::Refinanced) == 1);
    CHECK(telemetry.count(DebtEventKind::DebtSpiral) == 0);
    CHECK(telemetry.events().size() == 1 && telemetry.events()[0].id == b && telemetry.events()[0].from == a);
    CHECK(telemetry.events().size() == 1 && near(telemetry.events()[0].amount, ledger.outstanding(a, 13)));
    telemetry.record_refinance(ledger, d, 16);
    CHECK(telemetry.count(DebtEventKind::Refinanced) == 2);
    CHECK(telemetry.count(DebtEventKind::DebtSpiral) == 1);
    CHECK(telemetry.events().back().kind == DebtEventKind::DebtSpiral);
    CHECK(near(telemetry.events().back().amount, 3.0));
    // 由来が無い・未知の識別子・負の手数は拒否し、記録を増やさない
    CHECK(throws_invalid([&] { telemetry.record_refinance(ledger, a, 16); }));
    CHECK(throws_invalid([&] { telemetry.record_refinance(ledger, 999, 16); }));
    CHECK(throws_invalid([&] { telemetry.record_refinance(ledger, d, -1); }));
    CHECK(telemetry.events().size() == 3);
}

// 再融資の連鎖の上限（既定値 2、#389 仮）を確かめる。上限を超える申込みは不承認で帳簿を変えず、承認時だけ由来を記録する。
void test_refinance_cap() {
    // 既定値は仮の 2（#389）
    const LoanPolicy defaults{};
    CHECK(defaults.max_refinance_depth == 2);

    // 残高の上限に掛からないよう大きくする（連鎖の上限だけを確かめる）
    LoanPolicy policy{};
    policy.credit_limit = 100.0;
    policy.max_refinance_depth = 2;
    const RepaymentPlan plan = make_plan(RepaymentSource::MaterialRecovery, 30.0, 30, 0.9);

    DebtLedger ledger;
    LoanRequest fresh;
    fresh.type = DebtType::Material;
    fresh.principal = 2.0;
    fresh.issued_ply = 10;
    fresh.plan = plan;
    // 新規の融資（由来なし）は連鎖の長さ 0 で承認される
    const LoanDecision a = commit_loan(ledger, fresh, policy);
    CHECK(a.approved && a.id == 1);

    // a の返済に充てる再融資は連鎖 1 で承認され、由来が記録される
    LoanRequest refi = fresh;
    refi.issued_ply = 12;
    refi.refinance_of = {a.id};
    const LoanDecision b = commit_loan(ledger, refi, policy);
    CHECK(b.approved && b.id == 2);
    CHECK(ledger.refinanced_from(b.id).size() == 1 && ledger.refinanced_from(b.id)[0] == a.id);
    CHECK(ledger.refinance_depth(b.id) == 1);

    // b の返済に充てる再融資は連鎖 2 で、上限 2 以内なので承認される
    refi.issued_ply = 14;
    refi.refinance_of = {b.id};
    const LoanDecision c = commit_loan(ledger, refi, policy);
    CHECK(c.approved && c.id == 3);
    CHECK(ledger.refinance_depth(c.id) == 2);

    // c の返済に充てる再融資は連鎖 3 で上限を超え、試算でも発行でも不承認。帳簿は変わらない
    refi.issued_ply = 16;
    refi.refinance_of = {c.id};
    const LoanDecision over_preview = evaluate_loan(ledger, refi, policy);
    CHECK(!over_preview.approved);
    CHECK(over_preview.reason == LoanReason::RefinanceLimitExceeded);
    const std::size_t before = ledger.entries().size();
    const LoanDecision over = commit_loan(ledger, refi, policy);
    CHECK(!over.approved && over.id == 0);
    CHECK(over.reason == LoanReason::RefinanceLimitExceeded);
    CHECK(ledger.entries().size() == before);

    // 複数の旧債務のうち最も長い連鎖で判定する（a と c の組は連鎖 3、上限超過）
    refi.refinance_of = {a.id, c.id};
    CHECK(!evaluate_loan(ledger, refi, policy).approved);
    // 上限を 3 に広げると同じ申込みが承認される（上限の境界）
    LoanPolicy loose = policy;
    loose.max_refinance_depth = 3;
    CHECK(evaluate_loan(ledger, refi, loose).approved);

    // 上限 0 は再融資だけを禁じ、新規の融資は承認する
    LoanPolicy none = policy;
    none.max_refinance_depth = 0;
    refi.refinance_of = {a.id};
    CHECK(evaluate_loan(ledger, refi, none).reason == LoanReason::RefinanceLimitExceeded);
    CHECK(evaluate_loan(ledger, fresh, none).approved);
    CHECK(throws_invalid([&] {
        LoanPolicy bad = policy;
        bad.max_refinance_depth = -1;
        (void)evaluate_loan(ledger, fresh, bad);
    }));

    // 未知の旧債務と同じ旧債務の重複は拒否する（不承認ではなく例外）
    refi.refinance_of = {999};
    CHECK(throws_invalid([&] { (void)evaluate_loan(ledger, refi, policy); }));
    refi.refinance_of = {a.id, a.id};
    CHECK(throws_invalid([&] { (void)evaluate_loan(ledger, refi, policy); }));
    CHECK(ledger.entries().size() == 3);
}

} // namespace

int main() {
    test_rates_and_names();
    test_required_repayment();
    test_risk_and_credit();
    test_status_transitions();
    test_default_and_limit();
    test_repayment_allocation();
    test_source_repayment();
    test_summary();
    test_loan_approval_and_preview();
    test_loan_rejections();
    test_bank_score();
    test_telemetry();
    test_refinance_and_spiral();
    test_refinance_cap();
    if (g_failures != 0) {
        std::cerr << g_failures << " 件の検査が失敗しました\n";
        return 1;
    }
    std::cout << "eggra_bank_test: すべての検査が成功しました\n";
    return 0;
}
