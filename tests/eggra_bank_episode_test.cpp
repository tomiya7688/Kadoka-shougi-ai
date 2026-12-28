// エッグラ銀行（Issue #389）の検出・返済計画・EpisodeState の試験。先後反転・空の読み筋・別の手の採用も確かめる。

#include "kadoka/eggra_bank/debt_ledger_state.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::eggra_bank;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

int g_failures = 0;

// 条件が偽なら失敗を数えて表示する。
void check(bool ok, const char* expr, int line) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL line " << line << ": " << expr << "\n";
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

// USI 表記の合法手を探す。
Move usi(const Position& position, const std::string& text) {
    for (const Move& move : kadoka::shogi::generate_legal_moves(position)) {
        if (kadoka::shogi::move_to_usi(move) == text) {
            return move;
        }
    }
    throw std::runtime_error("no legal move " + text);
}

// 読み筋の USI 列を指し手の列にする。
std::vector<Move> line_of(Position position, const std::vector<std::string>& texts) {
    std::vector<Move> moves;
    for (const std::string& text : texts) {
        moves.push_back(usi(position, text));
        position = position.after_move(moves.back());
    }
    return moves;
}

// 状態へ1手を反映して局面を進める。
void advance(DebtLedgerState& state, Position& position, const std::string& text) {
    const Move move = usi(position, text);
    const Position next = position.after_move(move);
    state.on_transition(position, move, next);
    position = next;
}

// 指定の事象の件数を数える。
int count(const DebtLedgerState& state, BankEventKind kind) {
    int total = 0;
    for (const BankEvent& event : state.events()) {
        total += event.kind == kind ? 1 : 0;
    }
    return total;
}

// 角を捨てる局面。
const char* kSacrifice = "4k4/9/7g1/4p4/9/9/6B2/7R1/4K4 b - 1";

// 駒損・手損・玉形の検出と、先後反転で同じ値になることを確かめる。
void test_detector() {
    const DetectorConfig config;
    const Position black = Position::from_sfen(kSacrifice);
    const auto debts = detect_debts(black, usi(black, "3g5e"), config);
    CHECK(debts.size() == 1 && debts[0].type == DebtType::Material && debts[0].principal == 8.0);

    const Position white = Position::from_sfen("4k4/1r7/2b6/9/9/4P4/1G7/9/4K4 w - 1");
    const auto mirrored = detect_debts(white, usi(white, "7c5e"), config);
    CHECK(mirrored.size() == 1 && mirrored[0].principal == 8.0);

    const Position retreat = Position::from_sfen("4k4/9/9/9/4S4/9/9/9/K8 b - 1");
    const auto tempo = detect_debts(retreat, usi(retreat, "5e4f"), config);
    CHECK(tempo.size() == 1 && tempo[0].type == DebtType::Tempo);

    const Position castle = Position::from_sfen("4k4/9/9/9/9/9/9/4G4/4K4 b - 1");
    const auto shelter = detect_debts(castle, usi(castle, "5h5g"), config);
    CHECK(shelter.size() == 1 && shelter[0].type == DebtType::KingSafety && shelter[0].principal == 1.0);
}

// 読み筋から返済計画が作られ、読み筋が空なら確信度 0 になることを確かめる。
void test_plan_and_preview() {
    const DetectorConfig config;
    const Position start = Position::from_sfen(kSacrifice);
    const Move move = usi(start, "3g5e");
    const auto pv = line_of(start.after_move(move), {"5d5e", "2h2c", "5a4a"});

    const RepaymentPlan plan = build_repayment_plan(start, move, {pv}, DebtType::Material, config);
    CHECK(plan.expected_repayment == 6.0 && plan.confidence == 1.0 && plan.expected_maturity == 5);
    const RepaymentPlan half = build_repayment_plan(start, move, {pv, {}}, DebtType::Material, config);
    CHECK(half.confidence == 0.5);

    DebtLedgerState state(Color::Black);
    state.on_game_start(start);
    const MovePreview preview = state.preview(start, move, {pv}, 0.0);
    CHECK(preview.approved && preview.decisions.size() == 1);
    CHECK(state.ledger().entries().empty() && state.events().empty());
    const MovePreview empty = state.preview(start, move, {}, 0.0);
    CHECK(!empty.approved);
}

// 採用した手だけが発行され、実際の遷移で返済・期限超過・債務不履行になることを確かめる。
void test_episode() {
    Position position = Position::from_sfen(kSacrifice);
    const Move move = usi(position, "3g5e");
    const auto pv = line_of(position.after_move(move), {"5d5e", "2h2c", "5a4a"});
    DebtLedgerState state(Color::Black);
    state.on_game_start(position);
    state.select(move, state.preview(position, move, {pv}, 0.0));
    for (const char* text : {"3g5e", "5d5e", "2h2c", "5a4a"}) {
        advance(state, position, text);
    }
    CHECK(count(state, BankEventKind::LoanIssued) == 1);
    CHECK(count(state, BankEventKind::Payment) == 1);
    // 8 * (1 + 0.08 * 4) - 6 = 4.56
    CHECK(std::fabs(state.ledger().outstanding(1, 5) - 4.56) < 1e-9);
    for (const char* text : {"5i4i", "4a5a", "4i5i", "5a4a", "5i4i", "4a5a"}) {
        advance(state, position, text);
    }
    CHECK(count(state, BankEventKind::Delinquent) == 1);
    CHECK(count(state, BankEventKind::Default) == 1);
}

// 保留と違う手が指された場合と、否認された手の場合は発行しないことを確かめる。
void test_not_issued() {
    Position position = Position::from_sfen(kSacrifice);
    const Move move = usi(position, "3g5e");
    const auto pv = line_of(position.after_move(move), {"5d5e", "2h2c", "5a4a"});

    DebtLedgerState other(Color::Black);
    other.on_game_start(position);
    other.select(move, other.preview(position, move, {pv}, 0.0));
    Position next = position;
    advance(other, next, "5i4i");
    CHECK(other.ledger().entries().empty());

    DebtLedgerState rejected(Color::Black);
    rejected.on_game_start(position);
    rejected.select(move, rejected.preview(position, move, {}, 0.0));
    advance(rejected, position, "3g5e");
    CHECK(rejected.ledger().entries().empty());
    CHECK(count(rejected, BankEventKind::LoanRejected) == 1);
}

} // namespace

int main() {
    test_detector();
    test_plan_and_preview();
    test_episode();
    test_not_issued();
    if (g_failures != 0) {
        std::cerr << g_failures << " 件の検査が失敗しました\n";
        return 1;
    }
    std::cout << "eggra_bank_episode_test: すべての検査が成功しました\n";
    return 0;
}
