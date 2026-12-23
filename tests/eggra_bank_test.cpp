#include "kadoka/bank/eggra_bank.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

/*
{
  "責務": { "expect": "成立を期待する条件が偽なら、理由付きで例外を投げる" },
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" },
  "エラー": { "std::runtime_error": "条件が偽" }
}
*/
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "near": "2つの実数が許容誤差内で等しいかを判定する" },
  "引数": { "actual": "実際の値", "expected": "期待値" },
  "戻り値": "差が1e-9以下なら true",
  "エラー": "なし"
}
*/
bool near(double actual, double expected) {
    return std::fabs(actual - expected) <= 1e-9;
}

/*
{
  "責務": { "make_plan": "信頼度・予定返済額・期限を1件の予定返済を持つ返済計画にまとめる" },
  "引数": { "confidence": "信頼度", "amount": "予定返済額", "maturity": "返済期限の手数" },
  "戻り値": "テスト用の返済計画",
  "エラー": "なし"
}
*/
kadoka::bank::RepaymentPlan make_plan(double confidence, double amount, int maturity) {
    kadoka::bank::RepaymentPlan plan;
    plan.confidence = confidence;
    plan.expected_maturity = maturity;
    plan.expected_events.push_back({kadoka::bank::RepaymentSource::MaterialRecovery, amount, maturity});
    return plan;
}

/*
{
  "責務": { "expect_throws": "関数が std::invalid_argument を投げることを検査する" },
  "引数": { "action": "検査する処理", "message": "失敗理由" },
  "エラー": { "std::runtime_error": "例外が投げられなかった" }
}
*/
template <typename Action> void expect_invalid(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "test_normalize_and_interest": "正規化・利率・必要返済の式を検証する" },
  "エラー": { "std::runtime_error": "検証に失敗" }
}
*/
void test_normalize_and_interest() {
    using namespace kadoka::bank;
    expect(near(normalize_principal(DebtType::Material, 8.0), 8.0), "駒損の正規化が一致しません");
    expect_invalid([] { normalize_principal(DebtType::Tempo, -1.0); }, "負の損を拒否できません");
    expect_invalid([] { normalize_principal(DebtType::Tempo, std::numeric_limits<double>::quiet_NaN()); },
                   "NaN の損を拒否できません");
    expect(interest_rate_for(DebtType::KingSafety) > interest_rate_for(DebtType::Material),
           "玉形の借金が高利になっていません");
    expect(near(required_repayment(8.0, 0.1, 10), 16.0), "必要返済額の式が一致しません");
    expect(near(required_repayment(8.0, 0.1, 0), 8.0), "経過0手の必要返済額が元本と一致しません");
    expect_invalid([] { required_repayment(8.0, 0.1, -1); }, "負の経過手数を拒否できません");
}

/*
{
  "責務": { "test_credit_and_loan": "信用度・融資承認・銀行評価の式と閾値を検証する" },
  "エラー": { "std::runtime_error": "検証に失敗" }
}
*/
void test_credit_and_loan() {
    using namespace kadoka::bank;
    const RepaymentPlan plan = make_plan(0.8, 10.0, 20);
    expect(near(credit_score(plan, 16.0), 0.5), "信用度の式が一致しません");
    expect(near(credit_score(make_plan(1.0, 100.0, 20), 16.0), 1.0), "信用度が1を超えています");
    expect_invalid([&] { credit_score(plan, 0.0); }, "必要返済0を拒否できません");

    const CreditPolicy policy;
    expect(approve_loan(0.5, 0.3, policy), "閾値ちょうどの融資が承認されません");
    expect(!approve_loan(0.49, 0.1, policy), "信用度不足の融資が承認されています");
    expect(!approve_loan(0.9, 0.31, policy), "貸倒れ危険超過の融資が承認されています");

    CreditPolicy capped = policy;
    capped.tolerance_bonus_cap = 1.0;
    expect(near(bank_score(1.0, 5.0, 0.5, 0.2, capped), 1.3), "銀行評価の上限付き加点が一致しません");
    expect(near(bank_score(1.0, -3.0, 0.0, 0.0, capped), 1.0), "負の融資利益が加点されています");
}

/*
{
  "責務": { "test_ledger_issue_and_limits": "発行・上限・残高の利息加算を検証する" },
  "エラー": { "std::runtime_error": "検証に失敗" }
}
*/
void test_ledger_issue_and_limits() {
    using namespace kadoka::bank;
    CreditPolicy policy;
    policy.credit_limit = 20.0;
    policy.max_open_debts = 2;
    DebtLedger ledger(policy);

    const std::optional<DebtId> first = ledger.issue(DebtType::Material, 8.0, 0, make_plan(0.8, 10.0, 20), 0.1);
    expect(first.has_value() && *first == 1, "最初の借金番号が1になりません");
    const DebtEntry* entry = ledger.find(*first);
    expect(entry != nullptr && near(entry->principal, 8.0), "発行した元本が一致しません");
    expect(near(ledger.total_outstanding(), 8.0), "発行直後の残高が元本と一致しません");

    ledger.advance_to(10);
    expect(near(ledger.find(*first)->outstanding, 8.0 * (1.0 + 0.08 * 10)), "利息が経過手数から加算されていません");

    expect(ledger.issue(DebtType::Tempo, 1.0, 10, make_plan(0.8, 2.0, 30), 0.1).has_value(),
           "2件目の発行が拒否されました");
    expect(!ledger.issue(DebtType::KingSafety, 1.0, 10, make_plan(0.8, 2.0, 30), 0.1).has_value(),
           "未完了数の上限を超えて発行されました");
    expect(ledger.open_count() == 2, "未完了数が一致しません");

    DebtLedger small(CreditPolicy{5.0, 8, 0.5, 0.3, 1.0});
    expect(!small.issue(DebtType::Material, 8.0, 0, make_plan(0.8, 10.0, 20), 0.1).has_value(),
           "信用限度を超えて発行されました");

    expect_invalid([&] { ledger.issue(DebtType::Material, 0.0, 10, make_plan(0.8, 2.0, 30), 0.1); },
                   "元本0の発行を拒否できません");
    expect_invalid([&] { ledger.issue(DebtType::Material, 1.0, 10, make_plan(0.8, 2.0, 30), 1.5); },
                   "範囲外の貸倒れ危険を拒否できません");
    expect_invalid([&] { ledger.issue(DebtType::Material, 1.0, 10, make_plan(0.8, 2.0, 5), 0.1); },
                   "期限が発行手数より前の計画を拒否できません");
}

/*
{
  "責務": { "test_repayment_order_and_status": "返済の古い順充当、期限超過、Default と完済の遷移を検証する" },
  "エラー": { "std::runtime_error": "検証に失敗" }
}
*/
void test_repayment_order_and_status() {
    using namespace kadoka::bank;
    CreditPolicy policy;
    policy.credit_limit = 20.0;
    DebtLedger ledger(policy);
    const DebtId material = ledger.issue(DebtType::Material, 8.0, 0, make_plan(0.8, 10.0, 5), 0.1).value();
    const DebtId tempo = ledger.issue(DebtType::Tempo, 1.0, 0, make_plan(0.8, 2.0, 30), 0.1).value();

    expect(near(ledger.allocate_repayment(0, 3.0), 0.0), "充当後の余りが0になりません");
    expect(near(ledger.find(material)->outstanding, 5.0), "古い借金へ先に充当されていません");
    expect(near(ledger.find(tempo)->outstanding, 1.0), "新しい借金へ充当されています");

    const double rest = ledger.allocate_repayment(0, 10.0);
    expect(near(rest, 4.0), "全額充当後の余りが一致しません");
    expect(ledger.find(material)->status == DebtStatus::Closed, "完済した借金が Closed になりません");
    expect(ledger.find(tempo)->status == DebtStatus::Closed, "完済した借金が Closed になりません");
    expect(near(ledger.total_outstanding(), 0.0), "完済後の残高が0になりません");

    const DebtId late = ledger.issue(DebtType::KingSafety, 2.0, 1, make_plan(0.5, 1.0, 4), 0.2).value();
    ledger.advance_to(4);
    expect(ledger.find(late)->status == DebtStatus::Delinquent, "期限到来の未完済が Delinquent になりません");
    expect(ledger.total_outstanding() > 0.0, "期限超過の残高が計上されていません");
    ledger.mark_default(late);
    expect(ledger.find(late)->status == DebtStatus::Default, "Default へ遷移しません");
    expect_invalid([&] { ledger.mark_default(material); }, "完済済みの借金を Default にできません");
    expect_invalid([&] { ledger.mark_default(999); }, "存在しない番号を拒否できません");
    expect_invalid([&] { ledger.advance_to(3); }, "過去の手数への更新を拒否できません");
}

/*
{
  "責務": { "test_preview_by_copy": "候補の試算は帳簿のコピーで行い、本帳簿が変わらないことを検証する" },
  "エラー": { "std::runtime_error": "検証に失敗" }
}
*/
void test_preview_by_copy() {
    using namespace kadoka::bank;
    CreditPolicy policy;
    policy.credit_limit = 20.0;
    DebtLedger ledger(policy);
    ledger.issue(DebtType::Material, 8.0, 0, make_plan(0.8, 10.0, 20), 0.1);

    DebtLedger preview = ledger;
    preview.issue(DebtType::Tempo, 1.0, 0, make_plan(0.8, 2.0, 20), 0.1);
    expect(preview.open_count() == 2, "試算側の帳簿へ発行されていません");
    expect(ledger.open_count() == 1, "候補の試算が本帳簿を変更しました");
}

} // namespace

/*
{
  "責務": { "main": "銀行帳簿の純粋部分の試験を順に実行し、失敗があれば非0を返す" },
  "戻り値": "全件成功なら0、失敗なら1",
  "エラー": { "std::exception": "試験内で想定外の例外が出た場合は失敗として報告する" }
}
*/
int main() {
    try {
        test_normalize_and_interest();
        test_credit_and_loan();
        test_ledger_issue_and_limits();
        test_repayment_order_and_status();
        test_preview_by_copy();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
