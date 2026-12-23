#include "kadoka/league/population_evaluation.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/* {
  "責務": "[expect: 失敗した契約検証を位置と共にテスト失敗へ変換する]",
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" }
} */
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[near: 2つの浮動小数が許容誤差内で一致するかを判定する]",
  "引数": { "left": "比較する値", "right": "比較する値", "tolerance": "許容誤差" },
  "戻り値": { "equal": "許容誤差内で一致すればtrue" }
} */
bool near(double left, double right, double tolerance = 1e-9) {
    return std::abs(left - right) <= tolerance;
}

/* {
  "責務": "[make_id: テスト用の固定形式 ParticipantId を作る]",
  "引数": { "digit": "64桁を埋める16進数字1文字" },
  "戻り値": { "id": "sha256: 形式の ParticipantId" }
} */
kadoka::best::ParticipantId make_id(char digit) {
    return kadoka::best::ParticipantId{"sha256:" + std::string(64, digit)};
}

/* {
  "責務": "[win: 指定した勝者が勝つ1局を RatingStore に記録する]",
  "引数": { "store": "記録先", "winner": "勝者", "loser": "敗者", "winner_is_black": "勝者が先手ならtrue" }
} */
void win(kadoka::league::RatingStore& store, const kadoka::best::ParticipantId& winner,
         const kadoka::best::ParticipantId& loser, bool winner_is_black) {
    if (winner_is_black)
        store.record_result(winner, loser, kadoka::league::GameResult::black_win);
    else
        store.record_result(loser, winner, kadoka::league::GameResult::white_win);
}

/* {
  "責務": "[index_of: 評価結果の参加者一覧から ParticipantId の添字を探す]",
  "引数": { "evaluation": "評価結果", "id": "探す参加者ID" },
  "戻り値": { "index": "添字。見つからなければ一覧の大きさ" }
} */
std::size_t index_of(const kadoka::league::PopulationEvaluation& evaluation, const kadoka::best::ParticipantId& id) {
    for (std::size_t index = 0; index < evaluation.participants.size(); ++index) {
        if (evaluation.participants[index] == id)
            return index;
    }
    return evaluation.participants.size();
}

/* {
  "責務": "[check_cycle_with_loser: 循環する3個体と、全てに負ける1個体の相性を評価し、Nash重みと集団寄与を検証する]",
  "処理": [
    "A>B>C>A の循環を各組 3 局（2勝1敗）で作る",
    "D は全個体に 3 局とも負ける",
    "Nash 重みは循環3個体が等しく 1/3、D は 0 になる",
    "集団寄与は A・B・C が 1/6、D が 0 になる"
  ]
} */
void check_cycle_with_loser() {
    kadoka::league::RatingStore store(
        std::vector<kadoka::best::ParticipantId>{make_id('1'), make_id('2'), make_id('3'), make_id('4')});
    const auto a = make_id('1');
    const auto b = make_id('2');
    const auto c = make_id('3');
    const auto d = make_id('4');
    /* 各組は 2勝1敗（A>B, B>C, C>A）。先手後手を混ぜて、集計が色に依存しないことも確かめる */
    win(store, a, b, true);
    win(store, a, b, false);
    win(store, b, a, true);
    win(store, b, c, true);
    win(store, b, c, false);
    win(store, c, b, true);
    win(store, c, a, true);
    win(store, c, a, false);
    win(store, a, c, true);
    for (const auto* winner : {&a, &b, &c}) {
        for (int game = 0; game < 3; ++game)
            win(store, *winner, d, game % 2 == 0);
    }

    const kadoka::league::PopulationEvaluation evaluation = kadoka::league::evaluate_population(store);
    expect(evaluation.participants.size() == 4, "all rated participants should be evaluated");
    expect(evaluation.individual_ratings.size() == 4 && evaluation.individual_uncertainties.size() == 4,
           "individual ratings should be stored separately");
    expect(evaluation.matchup_vectors.size() == 4 && evaluation.matchup_games.size() == 4,
           "matchup vectors should be stored per participant");

    const std::size_t ia = index_of(evaluation, a);
    const std::size_t ib = index_of(evaluation, b);
    const std::size_t ic = index_of(evaluation, c);
    const std::size_t id = index_of(evaluation, d);
    expect(ia < 4 && ib < 4 && ic < 4 && id < 4, "every participant should be found in the evaluation");

    /* 循環と D の全敗が Nash 重みに出る */
    double weight_sum = 0.0;
    for (const double weight : evaluation.nash_weights)
        weight_sum += weight;
    expect(near(weight_sum, 1.0), "Nash weights should sum to 1");
    expect(near(evaluation.nash_weights[id], 0.0), "a participant that loses to all should get zero Nash weight");
    expect(near(evaluation.nash_weights[ia], 1.0 / 3.0) && near(evaluation.nash_weights[ib], 1.0 / 3.0) &&
               near(evaluation.nash_weights[ic], 1.0 / 3.0),
           "cycle participants should share the Nash weight equally");

    /* 対戦ベクトルは得点率、対局数は組ごとに数える */
    expect(evaluation.matchup_games[ia][ib] == 3 && evaluation.matchup_games[ib][ia] == 3,
           "matchup games should be counted in both directions");
    expect(near(evaluation.matchup_vectors[ia][ib], 2.0 / 3.0) && near(evaluation.matchup_vectors[ib][ia], 1.0 / 3.0),
           "matchup vectors should hold the score rate of each direction");
    expect(near(evaluation.matchup_vectors[ia][ib] + evaluation.matchup_vectors[ib][ia], 1.0),
           "matchup vectors of a pair should be complementary");
    expect(near(evaluation.matchup_vectors[id][ia], 0.0) && evaluation.matchup_games[id][ia] == 3,
           "a participant losing every game should have score rate 0 against each opponent");

    /* 集団寄与: 残りの集団の Nash 混合に勝つ個体だけ正になる */
    expect(near(evaluation.population_contributions[ia], 1.0 / 6.0) &&
               near(evaluation.population_contributions[ib], 1.0 / 6.0) &&
               near(evaluation.population_contributions[ic], 1.0 / 6.0),
           "cycle participants should each be needed against the rest");
    expect(near(evaluation.population_contributions[id], 0.0), "a dominated participant should have zero contribution");
}

/* {
  "責務": "[check_rating_hidden_member: Elo が低くても集団に必要な個体を find_rating_hidden_members が検出することを検証する]",
  "処理": [
    "A>B>C>A の循環と、A と B に勝つ X を作る",
    "X は C に負け、W の全員に負けるため、個体 rating は循環よりも低くなる",
    "X の集団寄与は正、rating は中央値より低いことを確認する",
    "W は集団寄与が 0 のため検出されないことを確認する"
  ]
} */
void check_rating_hidden_member() {
    const auto a = make_id('1');
    const auto b = make_id('2');
    const auto c = make_id('3');
    const auto x = make_id('4');
    const auto w1 = make_id('5');
    const auto w2 = make_id('6');
    kadoka::league::RatingStore store(std::vector<kadoka::best::ParticipantId>{a, b, c, x, w1, w2});
    /* A>B, B>C, C>A は各組 2勝1敗 */
    win(store, a, b, true);
    win(store, a, b, false);
    win(store, b, a, true);
    win(store, b, c, true);
    win(store, b, c, false);
    win(store, c, b, true);
    win(store, c, a, true);
    win(store, c, a, false);
    win(store, a, c, true);
    /* X は A と B に 3勝、C と W1・W2 に負ける。W1・W2 は A・B・C に全敗する */
    for (int game = 0; game < 3; ++game) {
        win(store, x, a, game % 2 == 0);
        win(store, x, b, game % 2 == 0);
        win(store, c, x, game % 2 == 0);
        win(store, w1, x, game % 2 == 0);
        win(store, w2, x, game % 2 == 0);
    }
    for (const auto* strong : {&a, &b, &c}) {
        for (int game = 0; game < 3; ++game) {
            win(store, *strong, w1, game % 2 == 0);
            win(store, *strong, w2, game % 2 == 0);
        }
    }

    const kadoka::league::PopulationEvaluation evaluation = kadoka::league::evaluate_population(store);
    const std::size_t ix = index_of(evaluation, x);
    const std::size_t iw = index_of(evaluation, w1);
    expect(ix < 6 && iw < 6, "fixture participants should be found in the evaluation");
    expect(evaluation.population_contributions[ix] > 1e-9,
           "X should be needed because it beats the Nash mixture of the cycle");
    expect(near(evaluation.population_contributions[iw], 0.0), "W1 should not be needed");

    const std::vector<kadoka::best::ParticipantId> hidden = kadoka::league::find_rating_hidden_members(evaluation);
    bool found_x = false;
    for (const kadoka::best::ParticipantId& member : hidden) {
        expect(!(member == w1), "a participant with zero contribution should not be reported");
        if (member == x)
            found_x = true;
    }
    expect(found_x, "X should be reported when its rating is below the median and its contribution is positive");
}

/* {
  "責務": "[check_hidden_member_rule: 中央値と集団寄与の判定規則を、手で作った評価結果で検証する]",
  "処理": [
    "中央値より厳密に低い rating かつ正の集団寄与の個体だけを返す",
    "rating が中央値と等しい個体は対象外とする"
  ]
} */
void check_hidden_member_rule() {
    kadoka::league::PopulationEvaluation evaluation;
    for (const char digit : {'1', '2', '3', '4'})
        evaluation.participants.push_back(make_id(digit));
    /* 中央値は (1400 + 1500) / 2 = 1450 */
    evaluation.individual_ratings = {1500.0, 1400.0, 1600.0, 1300.0};
    evaluation.individual_uncertainties = {350.0, 350.0, 350.0, 350.0};
    evaluation.population_contributions = {0.1, 0.2, 0.0, 0.3};
    const std::vector<kadoka::best::ParticipantId> hidden = kadoka::league::find_rating_hidden_members(evaluation);
    expect(hidden.size() == 2, "only low rating members with positive contribution should be reported");
    expect(hidden[0] == make_id('2') && hidden[1] == make_id('4'),
           "reported members should keep the participant order");

    /* 中央値と同じ rating の個体は対象外 */
    evaluation.individual_ratings = {1450.0, 1450.0, 1600.0, 1300.0};
    evaluation.population_contributions = {0.5, 0.5, 0.0, 0.0};
    expect(kadoka::league::find_rating_hidden_members(evaluation).size() == 0,
           "a rating equal to the median should not be reported");
}

/* {
  "責務": "[check_degenerate_populations: 空・1個体の集団で例外や誤った重みを出さないことを検証する]",
  "処理": [
    "空の RatingStore は空の評価を返す",
    "1個体は重み1、集団寄与0を返す"
  ]
} */
void check_degenerate_populations() {
    const kadoka::league::RatingStore empty(std::vector<kadoka::best::ParticipantId>{});
    const kadoka::league::PopulationEvaluation none = kadoka::league::evaluate_population(empty);
    expect(none.participants.empty() && none.nash_weights.empty(),
           "an empty population should give an empty evaluation");
    expect(kadoka::league::find_rating_hidden_members(none).empty(), "an empty population should report no members");

    const kadoka::best::ParticipantId only = make_id('1');
    const kadoka::league::RatingStore single(std::vector<kadoka::best::ParticipantId>{only});
    const kadoka::league::PopulationEvaluation one = kadoka::league::evaluate_population(single);
    expect(one.nash_weights.size() == 1 && near(one.nash_weights[0], 1.0), "one participant should get weight 1");
    expect(near(one.population_contributions[0], 0.0), "one participant should have zero contribution");
}

} /* namespace */

/* {
  "責務": "[main: 循環相性・Elo と集団寄与の差・縮退した集団の評価を検証する]",
  "戻り値": { "exit_code": "全検証成功時0" }
} */
int main() {
    try {
        check_cycle_with_loser();
        check_rating_hidden_member();
        check_hidden_member_rule();
        check_degenerate_populations();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
