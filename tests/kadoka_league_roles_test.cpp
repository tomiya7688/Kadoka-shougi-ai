#include "kadoka/league/league_roles.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/*
{
  "責務": "expect: 失敗した契約検証を例外としてテスト失敗へ変換する",
  "引数": {
    "condition": "成立を期待する条件",
    "message": "失敗理由"
  }
}
*/
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "make_id: テスト用の安定した個体IDを作る",
  "引数": "name: 個体名",
  "戻り値": "sha256接頭辞を模した個体ID"
}
*/
kadoka::best::ParticipantId make_id(const std::string& name) {
    return kadoka::best::ParticipantId{"sha256:" + name};
}

/*
{
  "責務": "expect_throws_invalid: 関数が std::invalid_argument を送出することを検証する",
  "引数": {
    "action": "実行する処理",
    "message": "失敗理由"
  }
}
*/
template <typename Action> void expect_throws_invalid(Action action, const char* message) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, message);
}

/*
{
  "責務": "test_matchup_matrix: 成績の双方向更新と平滑化得点率を検証する",
  "処理": "勝ち・負け・引き分けの mirror、自己対局の拒否、事前値による平滑化を確認する"
}
*/
void test_matchup_matrix() {
    const auto alpha = make_id("alpha");
    const auto beta = make_id("beta");
    kadoka::league::MatchupMatrix matrix;

    expect(matrix.expected_score(alpha, beta, 0.0) == 0.5, "empty matrix with no prior should score 0.5");
    expect(matrix.expected_score(alpha, beta, 2.0) == 0.5, "empty matrix with prior should score 0.5");

    matrix.record(alpha, beta, kadoka::league::Outcome::win);
    matrix.record(alpha, beta, kadoka::league::Outcome::draw);
    matrix.record(alpha, beta, kadoka::league::Outcome::loss);

    const auto alpha_row = matrix.record_of(alpha, beta);
    const auto beta_row = matrix.record_of(beta, alpha);
    expect(alpha_row.wins == 1 && alpha_row.draws == 1 && alpha_row.losses == 1,
           "subject row should keep the outcomes");
    expect(beta_row.wins == 1 && beta_row.draws == 1 && beta_row.losses == 1,
           "opponent row should mirror the outcomes");
    expect(alpha_row.games() == 3, "games should sum wins, draws and losses");

    // 得点は (1 + 0.5) / 3 であり、事前値を0にすると生の得点率と一致する。
    expect(std::fabs(matrix.expected_score(alpha, beta, 0.0) - 0.5) < 1e-12, "raw score should be 1.5 / 3");
    expect(std::fabs(matrix.expected_score(alpha, beta, 1.0) - 0.5) < 1e-12,
           "prior of 0.5 points should keep the score");

    matrix.record(alpha, beta, kadoka::league::Outcome::win);
    expect(std::fabs(matrix.expected_score(alpha, beta, 0.0) - 2.5 / 4.0) < 1e-12,
           "score should update after another win");

    expect_throws_invalid([&] { matrix.record(alpha, alpha, kadoka::league::Outcome::win); },
                          "self matchup should be rejected");
    expect_throws_invalid([&] { (void)matrix.expected_score(alpha, beta, -1.0); }, "negative prior should be rejected");
    expect_throws_invalid([&] { (void)matrix.expected_score(alpha, beta, std::nan("")); },
                          "NaN prior should be rejected");
}

/*
{
  "責務": "test_pfsp_weight: PFSP の重みと境界値を検証する",
  "処理": "指数0の一様化、得点率1の除外、指数と範囲外入力の拒否を確認する"
}
*/
void test_pfsp_weight() {
    using kadoka::league::pfsp_weight;
    expect(pfsp_weight(0.25, 0.0) == 1.0, "exponent 0 should be uniform");
    expect(pfsp_weight(1.0, 2.0) == 0.0, "a won matchup should get zero weight");
    expect(std::fabs(pfsp_weight(0.25, 2.0) - 0.5625) < 1e-12, "weight should be (1 - score)^p");
    expect_throws_invalid([] { (void)pfsp_weight(1.5, 2.0); }, "score above 1 should be rejected");
    expect_throws_invalid([] { (void)pfsp_weight(0.5, -1.0); }, "negative exponent should be rejected");
}

/*
{
  "責務": "test_pfsp_selection: 苦手な相手の優先と決定論性、全重み0の一様fallbackを検証する",
  "処理": "重み0の候補を全seedで避け、同じseedで同じ結果を返すことを確認する"
}
*/
void test_pfsp_selection() {
    const auto self = make_id("self");
    const auto strong_for_self = make_id("easy");
    const auto hard_for_self = make_id("hard");
    kadoka::league::MatchupMatrix matrix;
    for (int index = 0; index < 4; ++index) {
        matrix.record(self, strong_for_self, kadoka::league::Outcome::win);
        matrix.record(self, hard_for_self, kadoka::league::Outcome::loss);
    }

    const std::vector<kadoka::best::ParticipantId> candidates{strong_for_self, hard_for_self};
    for (std::uint64_t seed = 0; seed < 200; ++seed) {
        const auto chosen = kadoka::league::select_pfsp_opponent(self, candidates, matrix, {2.0, seed});
        expect(chosen == hard_for_self, "PFSP should never choose a matchup the subject already wins");
    }

    const kadoka::league::PfspOptions options{2.0, 7};
    const auto first = kadoka::league::select_pfsp_opponent(self, candidates, matrix, options);
    const auto second = kadoka::league::select_pfsp_opponent(self, candidates, matrix, options);
    expect(first == second, "same seed should select the same opponent");

    // 全候補の重みが0なら一様に選ぶ。両候補とも勝っている組では、どちらかが必ず選ばれる。
    kadoka::league::MatchupMatrix all_won;
    all_won.record(self, strong_for_self, kadoka::league::Outcome::win);
    all_won.record(self, hard_for_self, kadoka::league::Outcome::win);
    bool saw_first = false;
    bool saw_second = false;
    for (std::uint64_t seed = 0; seed < 200; ++seed) {
        const auto chosen = kadoka::league::select_pfsp_opponent(self, candidates, all_won, {2.0, seed});
        saw_first = saw_first || chosen == strong_for_self;
        saw_second = saw_second || chosen == hard_for_self;
    }
    expect(saw_first && saw_second, "all-zero weights should fall back to a uniform choice");

    expect_throws_invalid([&] { (void)kadoka::league::select_pfsp_opponent(self, {}, matrix, options); },
                          "empty candidates should be rejected");
    expect_throws_invalid([&] { (void)kadoka::league::select_pfsp_opponent(self, {self}, matrix, options); },
                          "self should not be a candidate");
    expect_throws_invalid(
        [&] { (void)kadoka::league::select_pfsp_opponent(self, {hard_for_self, hard_for_self}, matrix, options); },
        "duplicate candidates should be rejected");
}

/*
{
  "責務": "test_role_opponents: 役割ごとの相手選択規則を検証する",
  "処理": "Main Exploiter が Main を狙い、Main と League Exploiter が自分以外から選ぶことを確認する"
}
*/
void test_role_opponents() {
    using kadoka::league::LeagueRole;
    const auto main = make_id("main");
    const auto exploiter = make_id("main_exploiter");
    const auto other = make_id("other");
    const std::vector<kadoka::best::ParticipantId> pool{main, exploiter, other};
    kadoka::league::MatchupMatrix matrix;
    const kadoka::league::PfspOptions options{2.0, 3};

    expect(kadoka::league::select_opponent_for_role(LeagueRole::main_exploiter, exploiter, main, pool, matrix,
                                                    options) == main,
           "main exploiter should always target the current main");

    for (std::uint64_t seed = 0; seed < 50; ++seed) {
        const kadoka::league::PfspOptions seeded{2.0, seed};
        const auto league_choice =
            kadoka::league::select_opponent_for_role(LeagueRole::league_exploiter, other, main, pool, matrix, seeded);
        expect(league_choice != other, "league exploiter should not choose itself");
        const auto main_choice =
            kadoka::league::select_opponent_for_role(LeagueRole::main, main, main, pool, matrix, seeded);
        expect(main_choice != main, "main should not choose itself");
    }

    expect_throws_invalid(
        [&] {
            (void)kadoka::league::select_opponent_for_role(LeagueRole::main_exploiter, main, main, pool, matrix,
                                                           options);
        },
        "main exploiter targeting itself should be rejected");
    expect_throws_invalid(
        [&] {
            (void)kadoka::league::select_opponent_for_role(LeagueRole::main_exploiter, exploiter, make_id("absent"),
                                                           pool, matrix, options);
        },
        "main missing from pool should be rejected");
}

/*
{
  "責務": "test_role_assignment: rating による役割割り当てと上限検査を検証する",
  "処理": "rating 降順、同点はID昇順、上限超過分は含めず、候補不足と重複を拒否することを確認する"
}
*/
void test_role_assignment() {
    using kadoka::league::LeagueRole;
    const std::vector<kadoka::league::RatedParticipant> candidates{
        {make_id("c"), 1500.0},
        {make_id("a"), 1600.0},
        {make_id("b"), 1600.0},
        {make_id("d"), 1400.0},
    };
    const kadoka::league::RoleQuota quota{1, 1, 1};
    const auto assignments = kadoka::league::assign_roles(candidates, quota);
    expect(assignments.size() == 3, "only the quota should be assigned");
    expect(assignments[0].id == make_id("a") && assignments[0].role == LeagueRole::main,
           "highest rating with smallest ID should become main");
    expect(assignments[1].id == make_id("b") && assignments[1].role == LeagueRole::main_exploiter,
           "next rating should become main exploiter");
    expect(assignments[2].id == make_id("c") && assignments[2].role == LeagueRole::league_exploiter,
           "third rating should become league exploiter");

    expect_throws_invalid([&] { (void)kadoka::league::assign_roles(candidates, {2, 2, 1}); },
                          "fewer candidates than quota should be rejected");
    const std::vector<kadoka::league::RatedParticipant> duplicated{{make_id("x"), 1.0}, {make_id("x"), 2.0}};
    expect_throws_invalid([&] { (void)kadoka::league::assign_roles(duplicated, {1, 0, 0}); },
                          "duplicate IDs should be rejected");
}

/*
{
  "責務": "test_exploiter_reset: Exploiter の作り直し判定を検証する",
  "処理": "対局数不足では作り直さず、十分な対局で得点率が閾値未満のときだけ作り直すことを確認する"
}
*/
void test_exploiter_reset() {
    const kadoka::league::ExploiterResetPolicy policy{10, 0.5};
    kadoka::league::MatchupRecord few_games{0, 0, 5};
    expect(!kadoka::league::should_reset_exploiter(few_games, policy), "too few games should not reset");

    kadoka::league::MatchupRecord weak{2, 0, 8};
    expect(kadoka::league::should_reset_exploiter(weak, policy), "low score with enough games should reset");

    kadoka::league::MatchupRecord even{5, 0, 5};
    expect(!kadoka::league::should_reset_exploiter(even, policy), "score equal to threshold should not reset");

    expect_throws_invalid([&] { (void)kadoka::league::should_reset_exploiter(weak, {10, 1.5}); },
                          "threshold above 1 should be rejected");
}

/*
{
  "責務": "test_role_names: 役割のID文字列を検証する",
  "処理": "3役割のID文字列が仕様どおりであることを確認する"
}
*/
void test_role_names() {
    expect(kadoka::league::to_string(kadoka::league::LeagueRole::main) == "main", "main name");
    expect(kadoka::league::to_string(kadoka::league::LeagueRole::main_exploiter) == "main_exploiter",
           "main exploiter name");
    expect(kadoka::league::to_string(kadoka::league::LeagueRole::league_exploiter) == "league_exploiter",
           "league exploiter name");
}

} // namespace

/*
{
  "責務": "main: 役割分離のリーグ純粋部分を検証するテストを実行する",
  "戻り値": "全検証が成功すれば0、失敗すれば1"
}
*/
int main() {
    try {
        test_matchup_matrix();
        test_pfsp_weight();
        test_pfsp_selection();
        test_role_opponents();
        test_role_assignment();
        test_exploiter_reset();
        test_role_names();
    } catch (const std::exception& error) {
        std::cerr << "league roles test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
