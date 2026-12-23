#include "kadoka/position.hpp"
#include "kadoka/specialty/eggra_bank_ledger.hpp"
#include "kadoka/types.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::specialty::approve_loan;
using kadoka::specialty::bank_score;
using kadoka::specialty::BankConfigV0;
using kadoka::specialty::credit_score;
using kadoka::specialty::DebtLedgerV0;
using kadoka::specialty::DebtStatus;
using kadoka::specialty::DebtType;
using kadoka::specialty::loan_value;
using kadoka::specialty::RepaymentPlan;
using kadoka::specialty::RepaymentSource;
using kadoka::specialty::required_repayment;

// {
//   責務: [require: 条件を確かめ、満たさなければ例外を送出する],
//   処理: [1: 条件が偽なら runtime_error を送出する],
//   引数: [condition: 確かめる条件] [message: 失敗時の説明],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 二つの値がほぼ等しいかを判定する],
//   処理: [1: 差の絶対値が 1e-9 以下なら true を返す],
//   引数: [a: 値] [b: 値],
//   戻り値: [ほぼ等しければ true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double a, const double b) {
    return std::fabs(a - b) <= 1e-9;
}

// {
//   責務: [plan_of: 返済計画を作る（テスト用）],
//   引数: [expected_repayment: 見込み返済額] [maturity: 期限の手数] [confidence: 確度],
//   戻り値: [返済計画],
//   副作用: [なし],
//   エラー: [なし]
// }
RepaymentPlan plan_of(const double expected_repayment, const std::uint32_t maturity, const double confidence) {
    RepaymentPlan plan;
    plan.source = RepaymentSource::MaterialRecovery;
    plan.expected_repayment = expected_repayment;
    plan.expected_maturity_ply = maturity;
    plan.confidence = confidence;
    return plan;
}

// {
//   責務: [advance: 盤面を変えずに手数だけ n 手進める（テスト用の遷移）],
//   引数: [ledger: 台帳] [n: 進める手数] [position: 対局の局面],
//   戻り値: [なし],
//   副作用: [ledger の手数と期限の状態を書き換える],
//   エラー: [なし]
// }
void advance(DebtLedgerV0& ledger, const int n, const Position& position) {
    const Move move{};
    for (int i = 0; i < n; ++i)
        ledger.on_transition(position, move, position);
}

// {
//   責務: [test_ledger_issue_and_limits: 件数上限・残額上限・発行時の検査を確かめる],
//   処理: [1: 件数上限で発行が拒否されることを見る] [2: 残額上限で拒否されることを見る] [3: 不正な元本で例外になることを見る],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件を満たさなければ runtime_error]
// }
void test_ledger_issue_and_limits() {
    DebtLedgerV0 ledger;
    ledger.on_game_start(Position::startpos());
    // 上限の仮の値（#389）を明示して検査する
    ledger.config.max_open_debts = 2;
    ledger.config.credit_limit = 5.0;

    const auto first = ledger.issue_debt(DebtType::Material, 2.0, plan_of(3.0, 10, 0.8), 0.1);
    require(first.has_value() && *first == 1, "first debt should be issued with id 1");
    require(ledger.can_issue(1.0), "a second debt within limits should be issuable");
    const auto second = ledger.issue_debt(DebtType::Tempo, 1.0, plan_of(2.0, 12, 0.7), 0.1);
    require(second.has_value() && *second == 2, "second debt should be issued with id 2");
    require(!ledger.can_issue(0.5), "the open-count limit must reject a third debt");
    require(!ledger.issue_debt(DebtType::Tempo, 0.5, plan_of(1.0, 12, 0.7), 0.1).has_value(),
            "a rejected issue must return nullopt");
    require(ledger.open_count() == 2, "rejected issue must not change the ledger");

    DebtLedgerV0 limited;
    limited.on_game_start(Position::startpos());
    limited.config.credit_limit = 1.5;
    require(limited.issue_debt(DebtType::Material, 1.0, plan_of(2.0, 10, 0.8), 0.1).has_value(),
            "a debt within the credit limit should be issued");
    require(!limited.issue_debt(DebtType::Material, 1.0, plan_of(2.0, 10, 0.8), 0.1).has_value(),
            "the credit limit must reject a debt that exceeds the total");

    bool rejected = false;
    try {
        ledger.issue_debt(DebtType::Material, -1.0, plan_of(2.0, 10, 0.8), 0.1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a non-positive principal must throw invalid_argument");
}

// {
//   責務: [test_interest_and_repayment: 必要返済額・利率・古い順の返済配分を確かめる],
//   処理: [1: 必要返済額が元本 × (1 + 利率 × 経過) になることを見る] [2: 返済が古い借金から配分されることを見る] [3: 残額0で Closed になることを見る],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件を満たさなければ runtime_error]
// }
void test_interest_and_repayment() {
    const Position start = Position::startpos();
    DebtLedgerV0 ledger;
    ledger.on_game_start(start);
    // 手数0で角損（Material）を発行する
    const auto material = ledger.issue_debt(DebtType::Material, 8.0, plan_of(10.0, 20, 0.8), 0.1);
    require(material.has_value(), "material debt should be issued");
    const auto tempo = ledger.issue_debt(DebtType::Tempo, 1.0, plan_of(2.0, 20, 0.6), 0.1);
    require(tempo.has_value(), "tempo debt should be issued");

    // 利率は種類ごとの設定から決まる（仮の値。#389）
    require(near(ledger.entries[0].interest_rate, 0.08), "material interest rate must come from config");
    require(near(ledger.entries[1].interest_rate, 0.12), "tempo interest rate must come from config");

    advance(ledger, 5, start);
    // 必要返済額 = 8 × (1 + 0.08 × 5) = 11.2
    require(near(required_repayment(ledger.entries[0], ledger.ply), 11.2), "required repayment formula is wrong");

    // 返済 3.0 は古い借金（Material）から配分される
    require(near(ledger.apply_repayment(3.0), 3.0), "repayment should be applied fully");
    require(near(ledger.entries[0].outstanding, 5.0), "oldest debt must be reduced first");
    require(near(ledger.entries[1].outstanding, 1.0), "newer debt must be untouched while the oldest is open");

    // 残り 6.0 は Material の残 5.0 を完済し、Tempo の残 1.0 も完済する
    require(near(ledger.apply_repayment(6.0), 6.0), "repayment beyond the first debt should flow to the next");
    require(ledger.entries[0].status == DebtStatus::Closed, "fully repaid debt must be Closed");
    require(ledger.entries[1].status == DebtStatus::Closed, "fully repaid second debt must be Closed");
    require(near(ledger.total_outstanding(), 0.0), "total outstanding must be zero after full repayment");
}

// {
//   責務: [test_maturity_and_default: 期限到来の延滞と、猶予を過ぎた Default を確かめる],
//   処理: [1: 期限より前は Open のままであることを見る] [2: 期限到来で Delinquent になることを見る] [3: 猶予を過ぎると Default になることを見る],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件を満たさなければ runtime_error]
// }
void test_maturity_and_default() {
    const Position start = Position::startpos();
    DebtLedgerV0 ledger;
    ledger.on_game_start(start);
    // 期限は手数 3。猶予は 0 手（仮の値。#389）
    require(ledger.issue_debt(DebtType::KingSafety, 2.0, plan_of(3.0, 3, 0.5), 0.2).has_value(),
            "king safety debt should be issued");

    advance(ledger, 2, start);
    require(ledger.entries[0].status == DebtStatus::Open, "debt before maturity must stay Open");
    advance(ledger, 1, start);
    require(ledger.entries[0].status == DebtStatus::Delinquent, "unpaid debt at maturity must be Delinquent");
    advance(ledger, 1, start);
    require(ledger.entries[0].status == DebtStatus::Default, "unpaid debt past the grace must be Default");

    // 猶予を2手にした台帳では、期限後2手まで Delinquent に留まる
    DebtLedgerV0 graced;
    graced.on_game_start(start);
    graced.config.default_grace_plies = 2;
    require(graced.issue_debt(DebtType::Material, 1.0, plan_of(2.0, 2, 0.5), 0.1).has_value(),
            "debt should be issued for the grace test");
    advance(graced, 3, start);
    require(graced.entries[0].status == DebtStatus::Delinquent, "grace plies must delay Default");
    // 猶予は期限後 2 手（手数 4 まで）。手数 5 で Default
    advance(graced, 1, start);
    require(graced.entries[0].status == DebtStatus::Delinquent, "debt must stay Delinquent within the grace");
    advance(graced, 1, start);
    require(graced.entries[0].status == DebtStatus::Default, "Default must follow the grace plies");
}

// {
//   責務: [test_preview_and_scores: 候補の試算評価（台帳を変えない）と信用度・採算・承認・銀行スコアを確かめる],
//   処理: [1: can_issue が台帳を変えないことを見る] [2: 信用度・採算の式を見る] [3: 承認の閾値を見る] [4: 銀行スコアが決定論的に計算されることを見る],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件を満たさなければ runtime_error]
// }
void test_preview_and_scores() {
    DebtLedgerV0 ledger;
    ledger.on_game_start(Position::startpos());
    const std::size_t before = ledger.entries.size();
    require(ledger.can_issue(1.0), "preview must allow a debt within limits");
    require(ledger.entries.size() == before && ledger.next_id == 1, "preview must not mutate the ledger");

    const RepaymentPlan plan = plan_of(4.0, 10, 0.5);
    // 信用度 = 0.5 × 4.0 ÷ 必要返済額。必要返済額は 2.0 × (1 + 0.08 × 0) = 2.0 とする（発行時点）
    const double required = 2.0;
    require(near(credit_score(plan.confidence, plan.expected_repayment, required), 1.0),
            "credit score formula is wrong");
    require(near(credit_score(0.5, 4.0, 0.0), 0.0), "non-positive required repayment must give score 0");

    // 採算 = 4.0 − 2.0 − (2.0 × 0.08 × 10) − 0.5 = −0.1
    require(near(loan_value(plan, 2.0, 0.08, 0, 0.5), -0.1), "loan value formula is wrong");

    const BankConfigV0 config;
    require(approve_loan(0.6, 0.2, config), "score and risk within thresholds must be approved");
    require(!approve_loan(0.4, 0.2, config), "score below min_credit must be rejected");
    require(!approve_loan(0.6, 0.4, config), "risk above max_default must be rejected");

    // 銀行スコア = 1.0 + 0.9 − 0.5 × 2.0 − 2.0 × 0.1 = 0.7
    require(near(bank_score(1.0, 0.9, 2.0, 0.1, config), 0.7), "bank score formula is wrong");
}

} // namespace

// {
//   責務: [main: エッグラ銀行 v0 の台帳・利息・期限・融資承認・銀行スコアの検査を順に実行する],
//   処理: [1: 各検査を実行する] [2: 失敗があれば理由を表示して終了コード1を返す],
//   引数: [なし],
//   戻り値: [全検査が通れば 0、失敗があれば 1],
//   副作用: [失敗時に標準エラーへ理由を書く],
//   エラー: [検査が失敗した時は終了コード1]
// }
int main() {
    try {
        test_ledger_issue_and_limits();
        test_interest_and_repayment();
        test_maturity_and_default();
        test_preview_and_scores();
    } catch (const std::exception& error) {
        std::cerr << "eggra_bank_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
