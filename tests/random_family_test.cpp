#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/random_avoid/random_avoid.hpp"
#include "kadoka/random_avoid/random_family.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::bad_move::same_move;
using kadoka::random_avoid::add_decision;
using kadoka::random_avoid::choose_epsilon_greedy;
using kadoka::random_avoid::choose_phase_random;
using kadoka::random_avoid::GamePhase;
using kadoka::random_avoid::choose_rank;
using kadoka::random_avoid::choose_softmax;
using kadoka::random_avoid::family_name;
using kadoka::random_avoid::kl_from_greedy;
using kadoka::random_avoid::RandomDecision;
using kadoka::random_avoid::RandomFamilyConfig;
using kadoka::random_avoid::RandomFamilyKind;
using kadoka::random_avoid::RandomnessBudget;
using kadoka::random_avoid::RandomSeedKey;
using kadoka::random_avoid::regret;
using kadoka::random_avoid::shannon_entropy;
using kadoka::random_avoid::validate_family_config;
using kadoka::shogi::Move;
using kadoka::shogi::Square;

/*
{
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "期待条件が偽の場合"
  }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "make_move: 移動元と行先で区別できる盤上の指し手を作る",
  "引数": {
    "from_file": "移動元の筋",
    "from_rank": "移動元の段",
    "to_file": "行先の筋",
    "to_rank": "行先の段"
  },
  "戻り値": {
    "move": "作った指し手"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
Move make_move(const std::uint8_t from_file, const std::uint8_t from_rank, const std::uint8_t to_file,
               const std::uint8_t to_rank) {
    Move move{};
    move.from = Square{from_file, from_rank};
    move.to = Square{to_file, to_rank};
    return move;
}

/* 4手の合法手（区別できる手の並び）を返す */
std::vector<Move> four_moves() {
    return {make_move(0, 0, 0, 1), make_move(1, 0, 1, 1), make_move(2, 0, 2, 1), make_move(3, 0, 3, 1)};
}

/*
{
  "責務": "index_of: 手の並びの中での添字を求める",
  "引数": {
    "moves": "手の並び",
    "move": "探す手"
  },
  "戻り値": {
    "index": "見つかった添字。無ければ件数"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::size_t index_of(const std::vector<Move>& moves, const Move& move) {
    for (std::size_t i = 0; i < moves.size(); ++i) {
        if (same_move(moves[i], move))
            return i;
    }
    return moves.size();
}

/*
{
  "責務": "test_family_config_schema: Random Family の設定スキーマと名前、範囲外の値の拒否を検証する",
  "処理": ["既定値が有効なことを確かめる", "各方式の名前を確かめる", "温度 0・非有限値・epsilon の範囲外・負の lambda を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "検証に失敗した場合"
  }
}
*/
void test_family_config_schema() {
    RandomFamilyConfig config{};
    validate_family_config(config);
    require(family_name(RandomFamilyKind::uniform) == "pure_uniform_random_v1", "uniform family name");
    require(family_name(RandomFamilyKind::random_avoid) == "pure_random_avoid_v1", "random_avoid family name");
    require(family_name(RandomFamilyKind::softmax) == "pure_softmax_move_sampling_v1", "softmax family name");
    require(family_name(RandomFamilyKind::epsilon_greedy) == "pure_epsilon_greedy_v1", "epsilon family name");
    require(family_name(RandomFamilyKind::rank) == "pure_rank_sampling_v1", "rank family name");

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    RandomFamilyConfig bad{};
    bad.temperature = 0.0;
    bool thrown = false;
    try {
        validate_family_config(bad);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "temperature 0 must be rejected");

    for (const double value : {nan, inf}) {
        RandomFamilyConfig config_bad_temperature{};
        config_bad_temperature.temperature = value;
        RandomFamilyConfig config_bad_epsilon{};
        config_bad_epsilon.epsilon = value;
        RandomFamilyConfig config_bad_lambda{};
        config_bad_lambda.lambda = value;
        for (const RandomFamilyConfig* candidate : {&config_bad_temperature, &config_bad_epsilon, &config_bad_lambda}) {
            bool rejected = false;
            try {
                validate_family_config(*candidate);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            require(rejected, "non-finite family parameter must be rejected");
        }
    }

    RandomFamilyConfig epsilon_out{};
    epsilon_out.epsilon = 1.5;
    thrown = false;
    try {
        validate_family_config(epsilon_out);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "epsilon above 1 must be rejected");

    RandomFamilyConfig lambda_negative{};
    lambda_negative.lambda = -0.1;
    thrown = false;
    try {
        validate_family_config(lambda_negative);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative lambda must be rejected");
}

/*
{
  "責務": "test_softmax_probabilities: softmax の確率が式どおりで、同じ入力なら同じ手になることを検証する",
  "処理": ["評価値 0 と 1 の確率が exp の比と一致することを確かめる", "同じ引数で2回呼んで同じ結果になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "検証に失敗した場合"
  }
}
*/
void test_softmax_probabilities_and_reproducibility() {
    const std::vector<Move> legal = four_moves();
    const std::vector<double> scores = {0.0, 1.0, 2.0, 0.5};
    const RandomSeedKey key{5, 6, 7};
    const RandomDecision first = choose_softmax(key, 1, 2, legal, scores, 1.0);
    const RandomDecision second = choose_softmax(key, 1, 2, legal, scores, 1.0);
    require(first.selected.has_value() && second.selected.has_value(), "softmax must select when legal moves exist");
    require(same_move(*first.selected, *second.selected), "same inputs must reproduce the same softmax move");
    require(first.seed == second.seed, "same inputs must reproduce the seed");
    require(first.candidates.size() == legal.size(), "softmax candidates must be all legal moves");

    const double total = std::exp(0.0) + std::exp(1.0) + std::exp(2.0) + std::exp(0.5);
    const std::size_t index = index_of(legal, *first.selected);
    require(index < legal.size(), "selected softmax move must be legal");
    require(std::abs(first.probability - std::exp(scores[index]) / total) < 1e-12,
            "softmax probability must match exp(score / T) / sum");
}

/*
{
  "責務": "test_softmax_temperature_flattens: 温度が大きいほど分布が一様に近づくことを検証する",
  "処理": ["T=1000 の分布のエントロピーが log(4) に近いことを確かめる", "T=0.01 では最大の評価の手が確率 1 に近いことを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "検証に失敗した場合"
  }
}
*/
void test_softmax_temperature_flattens() {
    const std::vector<Move> legal = four_moves();
    const std::vector<double> scores = {0.0, 1.0, 2.0, 0.5};
    const RandomSeedKey key{1, 1, 1};

    const RandomDecision hot = choose_softmax(key, 0, 0, legal, scores, 1000.0);
    require(hot.selected.has_value(), "hot softmax must select");
    require(std::abs(hot.probability - 0.25) < 0.01, "very high temperature must be close to uniform");

    const RandomDecision cold = choose_softmax(key, 0, 0, legal, scores, 0.01);
    require(cold.selected.has_value() && same_move(*cold.selected, legal[2]),
            "very low temperature must select the best score");
    require(cold.probability > 0.999, "very low temperature must give the best move probability near 1");
}

/*
{
  "責務": "test_softmax_rejects_bad_inputs: softmax の入力の誤りを拒否することを検証する",
  "処理": ["件数の不一致・非有限の評価・温度 0 を拒否する", "合法手が無ければ selected は nullopt になる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "検証に失敗した場合"
  }
}
*/
void test_softmax_rejects_bad_inputs() {
    const std::vector<Move> legal = four_moves();
    const std::vector<double> short_scores = {0.0, 1.0};
    const std::vector<double> nan_scores = {0.0, std::numeric_limits<double>::quiet_NaN(), 1.0, 2.0};
    const RandomSeedKey key{1, 1, 1};
    int rejected = 0;
    try {
        static_cast<void>(choose_softmax(key, 0, 0, legal, short_scores, 1.0));
    } catch (const std::invalid_argument&) {
        ++rejected;
    }
    try {
        static_cast<void>(choose_softmax(key, 0, 0, legal, nan_scores, 1.0));
    } catch (const std::invalid_argument&) {
        ++rejected;
    }
    try {
        static_cast<void>(choose_softmax(key, 0, 0, legal, nan_scores, 0.0));
    } catch (const std::invalid_argument&) {
        ++rejected;
    }
    require(rejected == 3, "softmax must reject size mismatch, non-finite score, and zero temperature");

    const RandomDecision empty = choose_softmax(key, 0, 0, std::span<const Move>{}, std::span<const double>{}, 1.0);
    require(!empty.selected.has_value(), "empty legal moves must give nullopt");
}

/*
{
  "責務": "test_epsilon_greedy_extremes: epsilon が 0 なら最善手、1 なら乱択だけになることを検証する",
  "処理": ["epsilon=0 で全ての seed の組で最善手になることを確かめる", "epsilon=1 の確率が 1/n であることを確かめる", "最善手が合法手に無いと拒否することを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "検証に失敗した場合"
  }
}
*/
void test_epsilon_greedy_extremes() {
    const std::vector<Move> legal = four_moves();
    const Move best = legal[2];
    for (std::uint64_t ply = 0; ply < 50; ++ply) {
        const RandomDecision decision = choose_epsilon_greedy(RandomSeedKey{3, 4, 5}, 7, ply, legal, best, 0.0);
        require(decision.selected.has_value() && same_move(*decision.selected, best),
                "epsilon 0 must always select the best move");
    }

    const RandomDecision wild = choose_epsilon_greedy(RandomSeedKey{3, 4, 5}, 7, 0, legal, best, 1.0);
    require(std::abs(wild.probability - 0.25) < 1e-12, "epsilon 1 must give each legal move probability 1/n");

    bool rejected = false;
    try {
        static_cast<void>(choose_epsilon_greedy(RandomSeedKey{}, 0, 0, legal, make_move(8, 8, 8, 7), 0.1));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "best move outside legal moves must be rejected");
}

/*
{
  "責務": "test_epsilon_greedy_probability: 最善手の確率が 1-epsilon+epsilon/n であることを検証する",
  "処理": ["最善手が選ばれた時の記録確率を確かめる", "最善手以外が選ばれた時の記録確率を確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "検証に失敗した場合"
  }
}
*/
void test_epsilon_greedy_probability() {
    const std::vector<Move> legal = four_moves();
    const Move best = legal[0];
    const double epsilon = 0.2;
    bool saw_best = false;
    bool saw_other = false;
    for (std::uint64_t ply = 0; ply < 200; ++ply) {
        const RandomDecision decision = choose_epsilon_greedy(RandomSeedKey{9, 9, 9}, 1, ply, legal, best, epsilon);
        require(decision.selected.has_value(), "epsilon greedy must select");
        if (same_move(*decision.selected, best)) {
            saw_best = true;
            require(std::abs(decision.probability - (1.0 - epsilon + epsilon / 4.0)) < 1e-12,
                    "best move probability must be 1-epsilon+epsilon/n");
        } else {
            saw_other = true;
            require(std::abs(decision.probability - epsilon / 4.0) < 1e-12, "other move probability must be epsilon/n");
        }
    }
    require(saw_best && saw_other, "epsilon 0.2 over 200 plies must select both best and other moves");
}

/*
{
  "責務": "test_rank_sampling: 順位の確率が exp(-lambda r) の正規化どおりで、lambda=0 なら一様になることを検証する",
  "処理": ["lambda=0 の確率が 1/n であることを確かめる", "lambda=1 の先頭の確率が式どおりであることを確かめる", "負の lambda を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "検証に失敗した場合"
  }
}
*/
void test_rank_sampling() {
    const std::vector<Move> ranked = four_moves();
    const RandomDecision uniform = choose_rank(RandomSeedKey{2, 2, 2}, 0, 0, ranked, 0.0);
    require(uniform.selected.has_value() && std::abs(uniform.probability - 0.25) < 1e-12,
            "lambda 0 must be uniform over ranks");

    const RandomDecision decision = choose_rank(RandomSeedKey{2, 2, 2}, 0, 0, ranked, 1.0);
    require(decision.selected.has_value(), "rank must select");
    double total = 0.0;
    for (std::size_t rank = 0; rank < ranked.size(); ++rank)
        total += std::exp(-static_cast<double>(rank));
    const std::size_t index = index_of(ranked, *decision.selected);
    require(index < ranked.size(), "rank selected move must be ranked");
    require(std::abs(decision.probability - std::exp(-static_cast<double>(index)) / total) < 1e-12,
            "rank probability must be normalized exp(-lambda * rank)");

    const RandomDecision again = choose_rank(RandomSeedKey{2, 2, 2}, 0, 0, ranked, 1.0);
    require(same_move(*again.selected, *decision.selected), "rank must reproduce with the same seed");

    bool rejected = false;
    try {
        static_cast<void>(choose_rank(RandomSeedKey{}, 0, 0, ranked, -1.0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative lambda must be rejected");
}

/*
{
  "責務": "test_randomness_budget: エントロピー・KL・後悔量と累積の件数を検証する",
  "処理": ["一様分布のエントロピーが log(n) であることを確かめる", "greedy からの KL が -log p(最善) であることを確かめる", "後悔量と累積の件数を確かめる", "確率が不正な分布を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "検証に失敗した場合"
  }
}
*/
void test_randomness_budget() {
    const std::vector<double> uniform = {0.25, 0.25, 0.25, 0.25};
    require(std::abs(shannon_entropy(uniform) - std::log(4.0)) < 1e-12, "uniform entropy must be log(n)");

    const std::vector<double> scores = {0.0, 1.0, 2.0, 0.5};
    require(std::abs(kl_from_greedy(uniform, 2) - std::log(4.0)) < 1e-12, "kl from greedy must be -log p(best)");
    require(std::abs(regret(scores, 3) - 1.5) < 1e-12, "regret must be max minus chosen");
    require(regret(scores, 2) == 0.0, "choosing the best must have zero regret");

    const std::vector<double> point = {0.0, 1.0, 0.0, 0.0};
    require(shannon_entropy(point) == 0.0, "point mass entropy must be zero");
    require(std::isinf(kl_from_greedy(point, 0)), "zero probability for the best move must give infinite kl");

    RandomnessBudget budget{};
    add_decision(budget, uniform, scores, 3);
    add_decision(budget, point, scores, 1);
    require(budget.decisions == 2, "budget must count every decision");
    require(budget.stochastic_decisions == 1, "only the uniform decision is stochastic");
    require(std::abs(budget.cumulative_regret - 2.5) < 1e-12, "budget must accumulate regret (1.5 + 1.0)");

    bool rejected = false;
    try {
        const std::vector<double> bad_sum = {0.5, 0.2, 0.2, 0.2};
        static_cast<void>(shannon_entropy(bad_sum));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "probabilities not summing to 1 must be rejected");
}

/*
{
  "責務": "test_phase_random_dispatch: phase ごとに設定した方式へ振り分けられることを検証する",
  "処理": [
    "序盤は uniform（確率 1/4）、中盤は epsilon 0 で最善手、終盤は lambda 1000 の rank で最善手になることを確かめる",
    "同じ引数で同じ結果になることを確かめる",
    "random_avoid の指定と件数の不一致を拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "検証に失敗した場合"
  }
}
*/
void test_phase_random_dispatch() {
    const std::vector<Move> legal = four_moves();
    const std::vector<double> scores = {0.0, 1.0, 2.0, 0.5};
    const std::size_t best = 2;
    const RandomSeedKey key{11, 12, 13};

    std::array<RandomFamilyConfig, 3> configs{};
    configs[0].kind = RandomFamilyKind::uniform;
    configs[1].kind = RandomFamilyKind::epsilon_greedy;
    configs[1].epsilon = 0.0;
    configs[2].kind = RandomFamilyKind::rank;
    configs[2].lambda = 1000.0;

    const RandomDecision opening = choose_phase_random(key, 1, 3, GamePhase::opening, configs, legal, scores);
    require(opening.selected.has_value(), "opening uniform must select a move");
    require(std::abs(opening.probability - 0.25) < 1e-12, "opening uniform must give probability 1/4");

    for (std::uint64_t ply = 1; ply <= 20; ++ply) {
        const RandomDecision middle = choose_phase_random(key, 1, ply, GamePhase::middlegame, configs, legal, scores);
        require(middle.selected.has_value() && same_move(*middle.selected, legal[best]),
                "middlegame epsilon 0 must select the best move");
        const RandomDecision end = choose_phase_random(key, 1, ply, GamePhase::endgame, configs, legal, scores);
        require(end.selected.has_value() && same_move(*end.selected, legal[best]),
                "endgame rank with large lambda must select the best move");
    }

    const RandomDecision again = choose_phase_random(key, 1, 3, GamePhase::opening, configs, legal, scores);
    require(same_move(*again.selected, *opening.selected) && again.seed == opening.seed,
            "same phase inputs must reproduce the same decision");

    bool rejected_avoid = false;
    std::array<RandomFamilyConfig, 3> with_avoid = configs;
    with_avoid[0].kind = RandomFamilyKind::random_avoid;
    try {
        static_cast<void>(choose_phase_random(key, 1, 3, GamePhase::opening, with_avoid, legal, scores));
    } catch (const std::invalid_argument&) {
        rejected_avoid = true;
    }
    require(rejected_avoid, "random_avoid must be rejected at phase level");

    bool rejected_size = false;
    try {
        const std::vector<double> short_scores = {0.0, 1.0};
        static_cast<void>(choose_phase_random(key, 1, 3, GamePhase::endgame, configs, legal, short_scores));
    } catch (const std::invalid_argument&) {
        rejected_size = true;
    }
    require(rejected_size, "scores must match legal moves in size");
}

} /* namespace */

int main() {
    try {
        test_family_config_schema();
        test_softmax_probabilities_and_reproducibility();
        test_softmax_temperature_flattens();
        test_softmax_rejects_bad_inputs();
        test_epsilon_greedy_extremes();
        test_epsilon_greedy_probability();
        test_rank_sampling();
        test_randomness_budget();
        test_phase_random_dispatch();
    } catch (const std::exception& error) {
        std::cerr << "random_family_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "random_family_test passed\n";
    return 0;
}
