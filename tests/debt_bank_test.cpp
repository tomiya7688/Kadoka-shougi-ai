// {
//   責務: [kadoka_debt_bank_test: エッグラ銀行の帳簿（利息・期限・債務不履行・按分返済・承認）と評価 DebtBankObjective の決定性・候補の非変更を検証する],
//   依存: [kadoka_shogi_specialty]
// }

#include "kadoka/position.hpp"
#include "kadoka/specialty/debt_bank_objective.hpp"
#include "kadoka/specialty/debt_ledger.hpp"
#include "kadoka/specialty/objective.hpp"
#include "kadoka/types.hpp"

#include <cmath>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;
using kadoka::specialty::CandidateContext;
using kadoka::specialty::DebtBankConfig;
using kadoka::specialty::DebtBankObjective;
using kadoka::specialty::DebtEntry;
using kadoka::specialty::DebtLedgerState;
using kadoka::specialty::DebtProposal;
using kadoka::specialty::DebtStatus;
using kadoka::specialty::DebtType;
using kadoka::specialty::EpisodeState;
using kadoka::specialty::LoanReject;
using kadoka::specialty::ObjectiveResult;
using kadoka::specialty::RepaymentPlan;
using kadoka::specialty::RepaymentSource;

void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

void expect_near(const double actual, const double expected, const std::string& message) {
    require(std::fabs(actual - expected) <= 1e-9, message);
}

/*
{
  "責務": "move_of: 座標（筋・段）から指し手を作る",
  "処理": [
    "1: 移動元と移動先の座標を Square に入れる"
  ],
  "引数": {
    "from_file・from_rank・to_file・to_rank": "座標"
  },
  "戻り値": {
    "move": "指し手"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
Move move_of(int from_file, int from_rank, int to_file, int to_rank) {
    Move move;
    move.from = Square{static_cast<std::uint8_t>(from_file), static_cast<std::uint8_t>(from_rank)};
    move.to = Square{static_cast<std::uint8_t>(to_file), static_cast<std::uint8_t>(to_rank)};
    return move;
}

/*
{
  "責務": "CandidateContext を作る",
  "処理": [
    "1: 局面と指し手から手後の局面を求めて文脈に入れる"
  ],
  "引数": {
    "before": "指す前の局面",
    "move": "指し手"
  },
  "戻り値": {
    "context": "候補の文脈"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
CandidateContext candidate_after(const Position& before, const Move& move) {
    CandidateContext context;
    context.before = &before;
    context.move = move;
    context.after = before.after_move(move);
    return context;
}

/*
{
  "責務": "make_proposal: 試験用の借金の提案を作る",
  "処理": [
    "1: 損失・返済計画・債務不履行リスクを入れる"
  ],
  "引数": {
    "material": "駒損（歩）",
    "expected": "見込み返済額（歩）",
    "maturity": "見込み期限",
    "confidence": "信頼度",
    "risk": "債務不履行リスク"
  },
  "戻り値": {
    "proposal": "借金の提案"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
DebtProposal make_proposal(const double material, const double expected, const std::uint32_t maturity,
                           const double confidence, const double risk) {
    DebtProposal proposal;
    proposal.material_cost = material;
    proposal.plan.source = RepaymentSource::MaterialRecovery;
    proposal.plan.expected_repayment = expected;
    proposal.plan.expected_maturity_ply = maturity;
    proposal.plan.confidence = confidence;
    proposal.default_risk = risk;
    return proposal;
}

/*
{
  "責務": "issue: 提案から借金を作り、承認されれば帳簿へ発行する",
  "処理": [
    "1: detect_debts で候補を作る",
    "2: issue_loans で承認分を発行する",
    "3: 発行した id の数を返す"
  ],
  "引数": {
    "ledger": "帳簿",
    "proposal": "借金の提案"
  },
  "戻り値": {
    "count": "発行した件数"
  },
  "副作用": [
    "ledger を書き換える"
  ],
  "エラー": [
    "検査の失敗は例外"
  ]
}
*/
std::size_t issue(DebtLedgerState& ledger, const DebtProposal& proposal) {
    const auto requests = kadoka::specialty::detect_debts(proposal, ledger.ply, ledger.config);
    return ledger.issue_loans(requests).size();
}

/*
{
  "責務": "NoopEpisode: 借金以外の対局状態。評価は情報なしになる",
  "処理": [
    "1: 何もしない"
  ],
  "引数": [
    "なし"
  ],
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
struct NoopEpisode final : EpisodeState {
    void on_game_start(const Position&) override {}
    void on_transition(const Position&, Move, const Position&) override {}
};

// 先手の飛で 5h の角を取れる局面（先手番）
const char* kCaptureSfen = "k8/9/9/9/4R4/9/9/4b4/K8 b - 1";
// 先手の飛が静かに動く局面（先手番・取る駒なし）
const char* kQuietSfen = "k8/9/9/9/4R4/9/9/9/K8 b - 1";

/*
{
  "責務": "test_interest_and_maturity: 利息の計算・承認・発行・期限前の残高を検証する",
  "処理": [
    "1: 提案から借金を作り承認されることを確かめる",
    "2: 利息を含む残高が手数とともに増えることを確かめる",
    "3: 承認後の帳簿を確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "期待と違えば runtime_error"
  ]
}
*/
void test_interest_and_maturity() {
    const Position start = Position::from_sfen(kQuietSfen);
    const Move quiet = move_of(5, 5, 5, 6);
    const Position quiet_after = start.after_move(quiet);

    DebtLedgerState ledger;
    ledger.on_game_start(start);
    // 元本4・期限10手・見込み返済9・信頼度0.9・リスク0.1 → 必要返済 4*(1+0.08*10)=7.2、信用度 0.9*9/7.2=1.125
    const DebtProposal proposal = make_proposal(4.0, 9.0, 10, 0.9, 0.1);
    const auto requests = kadoka::specialty::detect_debts(proposal, ledger.ply, ledger.config);
    require(requests.size() == 1 && requests[0].type == DebtType::Material,
            "material cost must give one material debt");
    expect_near(requests[0].plan.expected_repayment, 9.0, "single debt must keep the whole expected repayment");

    const auto decisions = ledger.preview_loans(requests);
    require(decisions.size() == 1 && decisions[0].approved, "loan with credit 1.125 must be approved");
    expect_near(decisions[0].required_at_maturity, 7.2, "required repayment at maturity must be 7.2");
    expect_near(decisions[0].interest, 3.2, "interest must be 3.2");
    expect_near(decisions[0].loan_value, 9.0 - 4.0 - 3.2 - 0.1 * 2.0,
                "loan value must be repayment - principal - interest - penalty");
    require(ledger.entries.empty() && ledger.next_id == 1, "preview must not change the ledger");

    const auto ids = ledger.issue_loans(requests);
    require(ids.size() == 1 && ids[0] == 1, "approved loan must be issued with id 1");
    require(ledger.entries[0].status == DebtStatus::Open, "issued loan must be Open");
    expect_near(ledger.total_outstanding(), 4.0, "outstanding at issue must equal principal");

    // 5手後の残高は 4*(1+0.08*5)=5.6
    for (int i = 0; i < 5; ++i)
        ledger.on_transition(start, quiet, quiet_after);
    expect_near(ledger.total_outstanding(), 5.6, "outstanding after 5 plies must include interest");
    require(ledger.entries[0].status == DebtStatus::Open, "loan must stay Open before maturity");
}

/*
{
  "責務": "test_loan_rejections: 件数・露出・信用度・債務不履行リスクの各承認条件を検証する",
  "処理": [
    "1: 件数上限で OpenDebts",
    "2: 露出上限で Exposure",
    "3: 信用度不足で Credit",
    "4: リスク超過で DefaultRisk",
    "5: 期限が発生手数以下なら例外"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "期待と違えば runtime_error"
  ]
}
*/
void test_loan_rejections() {
    const Position start = Position::from_sfen(kQuietSfen);

    DebtBankConfig one_open;
    one_open.max_open_debts = 1;
    DebtLedgerState by_count;
    by_count.config = one_open;
    by_count.on_game_start(start);
    require(issue(by_count, make_proposal(4.0, 9.0, 10, 0.9, 0.1)) == 1, "first loan must be issued");
    const auto second =
        kadoka::specialty::detect_debts(make_proposal(1.0, 9.0, 10, 0.9, 0.1), by_count.ply, by_count.config);
    require(by_count.preview_loans(second)[0].reject == LoanReject::OpenDebts,
            "second loan must hit the open-debt limit");

    DebtBankConfig small_exposure;
    small_exposure.max_total_exposure = 5.0;
    DebtLedgerState by_exposure;
    by_exposure.config = small_exposure;
    by_exposure.on_game_start(start);
    const auto big = kadoka::specialty::detect_debts(make_proposal(4.0, 9.0, 10, 0.9, 0.1), 0, small_exposure);
    require(by_exposure.preview_loans(big)[0].reject == LoanReject::Exposure,
            "required 7.2 over limit 5 must hit exposure");

    DebtLedgerState ledger;
    ledger.on_game_start(start);
    const auto weak = kadoka::specialty::detect_debts(make_proposal(4.0, 9.0, 10, 0.5, 0.1), 0, ledger.config);
    require(ledger.preview_loans(weak)[0].reject == LoanReject::Credit, "credit 0.625 must be rejected");

    const auto risky = kadoka::specialty::detect_debts(make_proposal(4.0, 9.0, 10, 0.9, 0.5), 0, ledger.config);
    require(ledger.preview_loans(risky)[0].reject == LoanReject::DefaultRisk, "risk 0.5 must be rejected");

    bool thrown = false;
    try {
        (void)kadoka::specialty::detect_debts(make_proposal(4.0, 9.0, 0, 0.9, 0.1), 0, ledger.config);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "maturity at the issue ply must throw invalid_argument");
}

/*
{
  "責務": "test_repayment_allocation: 按分返済が古い順・決定的に行われ、種類が合わない借金へは充当されないことを検証する",
  "処理": [
    "1: 2件の借金を発行する",
    "2: 3歩を返済し、古い方が先に完済されることを確かめる",
    "3: 種類違いの返済が0になることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "期待と違えば runtime_error"
  ]
}
*/
void test_repayment_allocation() {
    const Position start = Position::from_sfen(kQuietSfen);
    DebtLedgerState ledger;
    ledger.on_game_start(start);
    require(issue(ledger, make_proposal(2.0, 4.0, 10, 0.9, 0.1)) == 1, "first loan must be issued");
    require(issue(ledger, make_proposal(2.0, 4.0, 10, 0.9, 0.1)) == 1, "second loan must be issued");

    const double tempo_applied = ledger.apply_repayment(DebtType::Tempo, 3.0);
    expect_near(tempo_applied, 0.0, "tempo repayment must not reach material debts");

    const double applied = ledger.apply_repayment(DebtType::Material, 3.0);
    expect_near(applied, 3.0, "3 pawns must be fully applied");
    require(ledger.entries[0].status == DebtStatus::Closed, "older loan must be closed first");
    expect_near(ledger.entries[1].repaid, 1.0, "remainder must go to the newer loan");
    require(ledger.entries[1].status == DebtStatus::Open, "newer loan must stay Open");

    bool thrown = false;
    try {
        (void)ledger.apply_repayment(DebtType::Material, -1.0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative repayment must throw invalid_argument");
}

/*
{
  "責務": "test_maturity_and_default: 期限到来の Delinquent・猶予後の Defaulted・期限前の状態を検証する",
  "処理": [
    "1: 借金を2件発行し、古い方だけ一部返済する",
    "2: 期限で一部返済は Delinquent・無返済は Defaulted になることを確かめる",
    "3: 猶予後に Delinquent が Defaulted になることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "期待と違えば runtime_error"
  ]
}
*/
void test_maturity_and_default() {
    const Position start = Position::from_sfen(kQuietSfen);
    const Move quiet = move_of(5, 5, 5, 6);
    const Position quiet_after = start.after_move(quiet);
    DebtLedgerState ledger;
    ledger.on_game_start(start);
    require(issue(ledger, make_proposal(2.0, 4.0, 3, 0.9, 0.1)) == 1, "first loan must be issued");
    require(issue(ledger, make_proposal(2.0, 4.0, 3, 0.9, 0.1)) == 1, "second loan must be issued");
    ledger.apply_repayment(DebtType::Material, 1.0);

    for (int i = 0; i < 2; ++i)
        ledger.on_transition(start, quiet, quiet_after);
    require(ledger.entries[0].status == DebtStatus::Open && ledger.entries[1].status == DebtStatus::Open,
            "both loans must stay Open before maturity");

    ledger.on_transition(start, quiet, quiet_after);
    require(ledger.entries[0].status == DebtStatus::Delinquent, "partly repaid loan must be Delinquent at maturity");
    require(ledger.entries[1].status == DebtStatus::Defaulted, "unpaid loan must be Defaulted at maturity");

    // 猶予4手を過ぎると Delinquent も Defaulted になる（期限3手 + 猶予4手 = 7手）
    for (int i = 0; i < 4; ++i)
        ledger.on_transition(start, quiet, quiet_after);
    require(ledger.entries[0].status == DebtStatus::Defaulted, "delinquent loan must be Defaulted after grace");
    require(ledger.open_debt_count() == 0, "no loan may remain open after default");
}

/*
{
  "責務": "test_capture_repays_material: 取った駒の価値で駒損の借金が返済されることを検証する",
  "処理": [
    "1: 駒取りの局面で駒損の借金を発行する",
    "2: 駒取りを採用すると返済額が正になり残高が減ることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "期待と違えば runtime_error"
  ]
}
*/
void test_capture_repays_material() {
    const Position capture = Position::from_sfen(kCaptureSfen);
    const Move take = move_of(5, 5, 5, 8);
    const Position take_after = capture.after_move(take);
    DebtLedgerState ledger;
    ledger.on_game_start(capture);
    // 元本2・期限20手 → 必要返済 2*(1+0.08*20)=5.2、信用度 0.9*6/5.2≈1.04
    require(issue(ledger, make_proposal(2.0, 6.0, 20, 0.9, 0.1)) == 1, "loan must be issued");
    const double before_outstanding = ledger.total_outstanding();

    ledger.on_transition(capture, take, take_after);
    require(ledger.entries[0].repaid > 0.0, "capturing a piece must repay material debt");
    require(ledger.total_outstanding() < before_outstanding, "outstanding must fall after a capture");
    require(ledger.ply == 1, "ply must count the adopted move");
}

/*
{
  "責務": "test_objective_scores_and_guards: 評価の値・既存減点・非変更・決定性・別種の状態の扱いを検証する",
  "処理": [
    "1: 提案のある候補は正のスコアと信頼度になることを確かめる",
    "2: 既存残高の減点で負になることを確かめる",
    "3: 評価は帳簿を変えず、同じ入力で同じ結果になることを確かめる",
    "4: 別種の状態は情報なしになることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "期待と違えば runtime_error"
  ]
}
*/
void test_objective_scores_and_guards() {
    const Position start = Position::from_sfen(kCaptureSfen);
    const Move take = move_of(5, 5, 5, 8);
    const Move quiet = move_of(5, 5, 5, 6);
    const CandidateContext take_candidate = candidate_after(start, take);
    const CandidateContext quiet_candidate = candidate_after(start, quiet);

    const DebtBankObjective objective([&](const CandidateContext& candidate) -> std::optional<DebtProposal> {
        if (candidate.move.to.file == take.to.file && candidate.move.to.rank == take.to.rank)
            return make_proposal(4.0, 9.0, 10, 0.9, 0.1);
        return std::nullopt;
    });

    DebtLedgerState ledger;
    ledger.on_game_start(start);
    const ObjectiveResult taken = objective.evaluate(take_candidate, ledger);
    // 承認採算 1.6 ÷ 4 = 0.4、信用度は 1.125 を 1 に丸める
    expect_near(taken.score, 0.4, "approved loan must score loan_value / scale");
    expect_near(taken.confidence, 1.0, "credit above 1 must be clamped to confidence 1");

    const ObjectiveResult plain = objective.evaluate(quiet_candidate, ledger);
    expect_near(plain.score, 0.0, "candidate without proposal and empty ledger must score 0");
    expect_near(plain.confidence, 0.0, "candidate without proposal must have confidence 0");

    // 既存の未返済 4 歩があると、提案のない候補は減点される（4*0.05/4 = 0.05）
    require(issue(ledger, make_proposal(4.0, 9.0, 10, 0.9, 0.1)) == 1, "existing loan must be issued");
    const std::size_t entries_before = ledger.entries.size();
    const std::uint32_t ply_before = ledger.ply;
    const ObjectiveResult penalized = objective.evaluate(quiet_candidate, ledger);
    expect_near(penalized.score, -0.05, "existing outstanding must reduce the score");

    const ObjectiveResult again = objective.evaluate(take_candidate, ledger);
    const ObjectiveResult once_more = objective.evaluate(take_candidate, ledger);
    require(again.score == once_more.score && again.confidence == once_more.confidence,
            "same input must give the same result");
    require(ledger.entries.size() == entries_before && ledger.ply == ply_before,
            "evaluation must not change the ledger");

    NoopEpisode other;
    const ObjectiveResult unknown = objective.evaluate(take_candidate, other);
    expect_near(unknown.score, 0.0, "other episode type must score 0");
    expect_near(unknown.confidence, 0.0, "other episode type must have confidence 0");
}

} // namespace

int main() {
    try {
        test_interest_and_maturity();
        test_loan_rejections();
        test_repayment_allocation();
        test_maturity_and_default();
        test_capture_repays_material();
        test_objective_scores_and_guards();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
