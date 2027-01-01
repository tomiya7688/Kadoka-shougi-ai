#undef NDEBUG
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/cem/cem_engine.hpp"
#include "kadoka/cem/cem_league.hpp"
#include "kadoka/cem/cross_entropy.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::cem;

namespace {

// {
//   責務: [same_move: Move に等値比較が無いため、全フィールドを比べる],
//   引数: [lhs: 比較する一方の手] [rhs: 比較するもう一方の手],
//   戻り値: [同じ手ならtrue]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [contains_move: 合法手の列に指定の手があるかを判定する],
//   引数: [moves: 合法手の列] [move: 探す手],
//   戻り値: [含まれればtrue]
// }
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [near: 二つの実数がほぼ等しいかを判定する],
//   引数: [lhs: 一方の値] [rhs: もう一方の値] [tolerance: 許す差],
//   戻り値: [差が許容以内ならtrue]
// }
bool near(double lhs, double rhs, double tolerance = 1e-9) {
    return std::fabs(lhs - rhs) <= tolerance;
}

// {
//   責務: [distribution_is_valid: 分布の和が1で、各候補が探索下限以上であることを確かめる],
//   引数: [probabilities: 分布] [floor: 探索下限],
//   戻り値: [有効ならtrue]
// }
bool distribution_is_valid(const std::vector<double>& probabilities, double floor) {
    double sum = 0.0;
    for (const double probability : probabilities) {
        if (probability < floor - 1e-12) {
            return false;
        }
        sum += probability;
    }
    return near(sum, 1.0, 1e-9);
}

// {
//   責務: [play_usi: USI の指し手を順に指して局面履歴を作る],
//   引数: [history: 初期の局面履歴（末尾が現在局面）] [moves: 指す USI の指し手の列],
//   戻り値: [指し終えた局面履歴]
// }
std::vector<Position> play_usi(std::vector<Position> history, const std::vector<std::string>& moves) {
    for (const std::string& text : moves) {
        const std::optional<Move> move = move_from_usi(history.back(), text);
        assert(move.has_value());
        history.push_back(history.back().after_move(*move));
    }
    return history;
}

// {
//   責務: [test_config_validation: 交差エントロピー法の設定の不正値を拒否し、有効な既定値を受け入れることを確かめる],
//   処理: [1: 既定値が有効 2: 標本数・反復・精鋭率・平滑化・探索下限の不正を拒否 3: 候補数×下限が 1 以上を拒否]
// }
void test_config_validation() {
    const CrossEntropyConfig defaults;
    assert(!validate_cross_entropy_config(defaults, 30).has_value());

    CrossEntropyConfig bad = defaults;
    bad.samples_per_iteration = 0;
    assert(validate_cross_entropy_config(bad, 30).has_value());
    bad = defaults;
    bad.max_iterations = 0;
    assert(validate_cross_entropy_config(bad, 30).has_value());
    bad = defaults;
    bad.elite_fraction = 0.0;
    assert(validate_cross_entropy_config(bad, 30).has_value());
    bad = defaults;
    bad.elite_fraction = 1.5;
    assert(validate_cross_entropy_config(bad, 30).has_value());
    bad = defaults;
    bad.smoothing = -0.1;
    assert(validate_cross_entropy_config(bad, 30).has_value());
    bad = defaults;
    bad.exploration_floor = -0.1;
    assert(validate_cross_entropy_config(bad, 30).has_value());
    assert(validate_cross_entropy_config(defaults, 0).has_value());

    // 候補数 × 下限が 1 以上だと確率の和を 1 に保てないため拒否する
    CrossEntropyConfig wide = defaults;
    wide.exploration_floor = 0.5;
    assert(validate_cross_entropy_config(wide, 2).has_value());
    expect_throws([&] {
        CrossEntropySampler sampler(2, wide);
        (void)sampler;
    });
    expect_throws([&] {
        CrossEntropySampler sampler(0, defaults);
        (void)sampler;
    });
}

// {
//   責務: [test_elite_count: 精鋭数が標本数×精鋭率の切り捨て（1 以上）になることを確かめる],
//   処理: [1: 既定の 64 件・20% で 12 件 2: 極端な精鋭率でも 1 件以上かつ標本数以下]
// }
void test_elite_count() {
    CrossEntropyConfig config;
    assert(elite_count_of(config) == 12);
    config.elite_fraction = 0.001;
    assert(elite_count_of(config) == 1);
    config.elite_fraction = 1.0;
    assert(elite_count_of(config) == config.samples_per_iteration);
}

// {
//   責務: [test_distribution_sums_to_one: 更新を重ねても分布の和が 1 で、各候補が探索下限以上であることを確かめる],
//   処理: [1: 様々な精鋭で 200 回更新する 2: 毎回 和と下限を確かめる]
// }
void test_distribution_sums_to_one() {
    CrossEntropyConfig config;
    config.seed = 11;
    CrossEntropySampler sampler(40, config);
    assert(distribution_is_valid(sampler.probabilities(), config.exploration_floor));
    for (int round = 0; round < 200; ++round) {
        std::vector<std::size_t> elites;
        for (int k = 0; k < 8; ++k) {
            elites.push_back(static_cast<std::size_t>((round * 7 + k * 3) % 40));
        }
        sampler.update_from_elites(elites);
        assert(distribution_is_valid(sampler.probabilities(), config.exploration_floor));
    }
}

// {
//   責務: [test_degenerate_distribution: 1 候補だけに精鋭が集中しても退化せず、他の候補は探索下限を保つことを確かめる],
//   処理: [1: 候補 5 だけを精鋭にして 300 回更新する 2: 候補 5 が最大で、他は下限、和は 1]
// }
void test_degenerate_distribution() {
    CrossEntropyConfig config;
    CrossEntropySampler sampler(10, config);
    const std::vector<std::size_t> only_five(config.samples_per_iteration / 2, 5);
    for (int round = 0; round < 300; ++round) {
        sampler.update_from_elites(only_five);
    }
    const std::vector<double>& probabilities = sampler.probabilities();
    assert(distribution_is_valid(probabilities, config.exploration_floor));
    // 非精鋭の不動点は ε / (1 - n ε 倍の keep × α)。平滑化の後に下限を混ぜるため、ε より少し大きい
    const double keep = 1.0 - 10.0 * config.exploration_floor;
    const double fixed_point = config.exploration_floor / (1.0 - keep * config.smoothing);
    for (std::size_t arm = 0; arm < probabilities.size(); ++arm) {
        if (arm != 5) {
            assert(probabilities[arm] >= config.exploration_floor);
            assert(near(probabilities[arm], fixed_point, 1e-6));
        }
    }
    assert(probabilities[5] > 0.95);
}

// {
//   責務: [test_uniform_control_keeps_distribution: uniform sampling の対照群では精鋭で分布が変わらないことを確かめる],
//   処理: [1: adapt_distribution を false にして精鋭で更新 2: 分布が一様のままであることを確かめる]
// }
void test_uniform_control_keeps_distribution() {
    CrossEntropyConfig config;
    config.adapt_distribution = false;
    CrossEntropySampler sampler(6, config);
    sampler.update_from_elites({2, 2, 2});
    for (const double probability : sampler.probabilities()) {
        assert(near(probability, 1.0 / 6.0));
    }
}

// {
//   責務: [test_synthetic_fixture_finds_best_arm: 既知の評価値の候補で、交差エントロピー法が最良の候補を選び分布を寄せることを確かめる],
//   処理: [1: 候補 5 だけ評価値が高い 12 候補で実行 2: 最良が 5、最後の分布で 5 が一様より大きいことを確かめる]
// }
void test_synthetic_fixture_finds_best_arm() {
    CrossEntropyConfig config;
    config.seed = 3;
    const ArmScorer scorer = [](std::size_t arm) -> std::optional<int> { return arm == 5 ? 500 : 10; };
    const CrossEntropyResult result = run_cross_entropy(12, config, scorer);
    assert(result.best_arm.has_value());
    assert(*result.best_arm == 5);
    assert(result.best_score == 500);
    assert(result.stop == CrossEntropyStop::IterationLimit);
    assert(result.iterations == config.max_iterations);
    assert(result.final_probabilities[5] > 1.0 / 12.0);

    // 収束の記録は完了した反復ごとに 1 件ずつ残り、最後の行は最終分布と一致する
    assert(result.trace.size() == result.iterations);
    for (std::size_t index = 0; index < result.trace.size(); ++index) {
        assert(result.trace[index].iteration == index);
        assert(result.trace[index].entropy >= 0.0);
        assert(result.trace[index].max_probability > 0.0 && result.trace[index].max_probability <= 1.0);
    }
    const CrossEntropyTrace& last = result.trace.back();
    assert(last.best_score == 500);
    assert(near(last.max_probability,
                *std::max_element(result.final_probabilities.begin(), result.final_probabilities.end())));
    assert(last.entropy < std::log(12.0));

    // 対照群（一様標本）は分布を変えないが、最良は同じ候補を見つける
    CrossEntropyConfig uniform = config;
    uniform.adapt_distribution = false;
    const CrossEntropyResult control = run_cross_entropy(12, uniform, scorer);
    assert(control.best_arm == result.best_arm);
    for (const double probability : control.final_probabilities) {
        assert(near(probability, 1.0 / 12.0));
    }
}

// {
//   責務: [test_sign_inversion: 評価値の符号を反転すると最良の候補も反転することを確かめる],
//   処理: [1: 評価値 -(arm-3)^2 で最良が 3 2: 符号を反転した評価値で最良が最も遠い候補になる]
// }
void test_sign_inversion() {
    CrossEntropyConfig config;
    config.seed = 4;
    const ArmScorer peak = [](std::size_t arm) -> std::optional<int> {
        const int offset = static_cast<int>(arm) - 3;
        return -(offset * offset);
    };
    const ArmScorer valley = [](std::size_t arm) -> std::optional<int> {
        const int offset = static_cast<int>(arm) - 3;
        return offset * offset;
    };
    const CrossEntropyResult high = run_cross_entropy(8, config, peak);
    assert(high.best_arm == std::optional<std::size_t>(3));
    assert(high.best_score == 0);
    const CrossEntropyResult low = run_cross_entropy(8, config, valley);
    // 谷の評価は端の候補（添字 7、差 4 の 16 点）が最大になる
    assert(low.best_arm == std::optional<std::size_t>(7));
    assert(low.best_score == 16);
}

// {
//   責務: [test_scorer_stop_keeps_best_so_far: 評価関数が途中で空を返したら、その評価を捨てて止まり、それまでの最良を返すことを確かめる],
//   処理: [1: 3 件目で空を返す評価関数で実行 2: 評価 3 件・停止理由 ScorerStopped・最良はそれまでの最大]
// }
void test_scorer_stop_keeps_best_so_far() {
    CrossEntropyConfig config;
    int calls = 0;
    const ArmScorer limited = [&](std::size_t arm) -> std::optional<int> {
        ++calls;
        if (calls > 3) {
            return std::nullopt;
        }
        return static_cast<int>(arm);
    };
    const CrossEntropyResult result = run_cross_entropy(64, config, limited);
    assert(result.stop == CrossEntropyStop::ScorerStopped);
    assert(result.evaluations == 3);
    assert(result.best_arm.has_value());
    assert(calls == 4);
}

// {
//   責務: [test_duplicates_are_not_evaluations: 既に評価した候補の再試行は評価数に数えず、標本数の内訳が合うことを確かめる],
//   処理: [1: 候補 2 件で 3 反復 2: 評価数は 2 以下、標本 = 評価 + 重複、反復数 3]
// }
void test_duplicates_are_not_evaluations() {
    CrossEntropyConfig config;
    config.max_iterations = 3;
    int calls = 0;
    const ArmScorer scorer = [&](std::size_t arm) -> std::optional<int> {
        ++calls;
        return static_cast<int>(arm);
    };
    const CrossEntropyResult result = run_cross_entropy(2, config, scorer);
    assert(result.evaluations <= 2);
    assert(result.evaluations == static_cast<std::uint64_t>(calls));
    assert(result.samples == result.evaluations + result.duplicate_trials);
    assert(result.duplicate_trials > 0);
    assert(result.iterations == 3);
    assert(result.stop == CrossEntropyStop::IterationLimit);
}

// {
//   責務: [test_ties_prefer_smaller_index: 評価値が同じなら、評価した候補のうち添字が最小のものを選ぶことを確かめる],
//   処理: [1: 全候補の評価値を同じにして実行 2: 評価された候補のうち最小の添字が最良]
// }
void test_ties_prefer_smaller_index() {
    CrossEntropyConfig config;
    config.seed = 9;
    std::vector<std::size_t> seen;
    const ArmScorer flat = [&](std::size_t arm) -> std::optional<int> {
        seen.push_back(arm);
        return 7;
    };
    const CrossEntropyResult result = run_cross_entropy(20, config, flat);
    assert(result.best_arm.has_value());
    std::size_t smallest = seen.front();
    for (const std::size_t arm : seen) {
        smallest = std::min(smallest, arm);
    }
    assert(*result.best_arm == smallest);
}

// {
//   責務: [test_seed_is_deterministic: 同じ seed と評価値なら、標本・分布・最良がすべて同じになることを確かめる],
//   処理: [1: 同じ設定で 2 回実行 2: 最良・評価数・重複数・分布が一致 3: seed を変えると標本の列が変わる]
// }
void test_seed_is_deterministic() {
    CrossEntropyConfig config;
    config.seed = 21;
    const ArmScorer scorer = [](std::size_t arm) -> std::optional<int> { return static_cast<int>((arm * 37) % 11); };
    const CrossEntropyResult first = run_cross_entropy(30, config, scorer);
    const CrossEntropyResult second = run_cross_entropy(30, config, scorer);
    assert(first.best_arm == second.best_arm);
    assert(first.best_score == second.best_score);
    assert(first.evaluations == second.evaluations);
    assert(first.duplicate_trials == second.duplicate_trials);
    assert(first.final_probabilities == second.final_probabilities);

    CrossEntropySampler left(30, config);
    CrossEntropyConfig other = config;
    other.seed = 22;
    CrossEntropySampler right(30, other);
    bool differs = false;
    for (int k = 0; k < 16; ++k) {
        differs = differs || left.draw_arm() != right.draw_arm();
    }
    assert(differs);
}

// {
//   責務: [test_rejects_invalid_arguments: 候補数 0・精鋭が空・候補の範囲外を拒否することを確かめる],
//   処理: [1: 候補 0 件で例外 2: 精鋭が空で例外 3: 候補の範囲外で例外]
// }
void test_rejects_invalid_arguments() {
    expect_throws(
        [] { (void)run_cross_entropy(0, CrossEntropyConfig{}, [](std::size_t) { return std::optional<int>(0); }); });
    CrossEntropySampler sampler(4, CrossEntropyConfig{});
    expect_throws([&] { sampler.update_from_elites({}); });
    expect_throws([&] { sampler.update_from_elites({4}); });
}

// {
//   責務: [test_engine_returns_legal_move_with_budget: 初期局面で合法手を返し、ノード上限を超えず、同じ入力で同じ結果になることを確かめる],
//   処理: [1: 上限 300 で 2 回探索 2: 合法手・ノード数・info の一致 3: 名前と履歴つき判定の有無]
// }
void test_engine_returns_legal_move_with_budget() {
    CrossEntropyMethodEngine engine;
    assert(engine.name() == "pure_cross_entropy_method");
    assert(engine.history_aware());

    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    SearchLimits limits;
    limits.node_limit = 300;

    const SearchResult first = engine.search(start, limits);
    const SearchResult second = engine.search(start, limits);
    assert(contains_move(legal, first.best_move));
    assert(first.nodes <= 300);
    assert(first.nodes > 0);
    assert(same_move(first.best_move, second.best_move));
    assert(first.score_cp == second.score_cp);
    assert(first.nodes == second.nodes);
    assert(first.info == second.info);
    assert(first.info.find("stop=node_limit") != std::string::npos);
    assert(first.info.find("duplicates=") != std::string::npos);
}

// {
//   責務: [test_engine_info_records_trace: 探索結果の info に完了した反復ごとの収束の推移が載ることを確かめる（#487）],
//   処理: [1: 予算を 3000 にして初期局面を探索 2: trace= の中の行数が iterations と一致し、先頭が反復 0 であることを確かめる]
// }
void test_engine_info_records_trace() {
    CrossEntropyMethodEngine engine;
    SearchLimits limits;
    limits.node_limit = 3000;
    const SearchResult result = engine.search(Position::startpos(), limits);

    const std::string key = "iterations=";
    const std::size_t at = result.info.find(key);
    assert(at != std::string::npos);
    const std::size_t iterations = std::stoul(result.info.substr(at + key.size()));
    assert(iterations > 0);

    const std::size_t open = result.info.find("trace=[");
    assert(open != std::string::npos);
    const std::size_t close = result.info.find(']', open);
    assert(close != std::string::npos);
    const std::string trace = result.info.substr(open + 7, close - open - 7);
    // 行は ';' で区切られ、各行は 反復:最良評価値:最大確率:エントロピー の 4 項目
    const std::size_t rows =
        trace.empty() ? 0 : static_cast<std::size_t>(std::count(trace.begin(), trace.end(), ';')) + 1;
    assert(rows == iterations);
    assert(trace.rfind("0:", 0) == 0);
}

// {
//   責務: [test_engine_time_limit_falls_back: 時間上限が 0 のとき評価せず、先頭の合法手を返すことを確かめる],
//   処理: [1: time_limit を 0 にして探索 2: nodes が 0、先頭の合法手、停止理由 time_limit を確かめる]
// }
void test_engine_time_limit_falls_back() {
    CrossEntropyMethodEngine engine;
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(0);
    const SearchResult result = engine.search(start, limits);
    assert(result.nodes == 0);
    assert(same_move(result.best_move, legal.front()));
    assert(result.info.find("stop=time_limit") != std::string::npos);
}

// {
//   責務: [test_cancel_api: 中断旗で探索が止まって合法 fallback を返し、取り消すと通常どおり探索することを確かめる],
//   処理: [1: 旗を立てて探索し stop=cancel と合法手を確かめる 2: 取り消して通常探索し stop=node_limit を確かめる]
// }
void test_cancel_api() {
    CrossEntropyMethodEngine engine;
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    SearchLimits limits;
    limits.node_limit = 200;

    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult cancelled = engine.search(start, limits);
    assert(cancelled.nodes == 0);
    assert(contains_move(legal, cancelled.best_move));
    assert(cancelled.info.find("stop=cancel") != std::string::npos);

    engine.clear_cancel();
    assert(!engine.cancel_requested());
    const SearchResult normal = engine.search(start, limits);
    assert(normal.nodes > 0);
    assert(contains_move(legal, normal.best_move));
    assert(normal.info.find("stop=node_limit") != std::string::npos);
}

// {
//   責務: [test_history_request: 履歴つき要求で探索でき、履歴の末尾が局面と違う要求を拒否することを確かめる],
//   処理: [1: 初期局面の履歴で探索 2: 空の履歴と末尾の不一致を拒否]
// }
void test_history_request() {
    CrossEntropyMethodEngine engine;
    std::vector<Position> history{Position::startpos()};
    SearchLimits limits;
    limits.node_limit = 120;
    const SearchResult result =
        engine.search(SearchRequest{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}});
    assert(contains_move(generate_legal_moves(history.back()), result.best_move));
    assert(result.nodes <= 120);

    const std::vector<Position> empty;
    const Position start = Position::startpos();
    expect_throws([&] {
        (void)engine.search(SearchRequest{start, limits, SearchHistoryView{std::span<const Position>(empty)}});
    });
    const Position after = start.after_move(generate_legal_moves(start).front());
    expect_throws([&] {
        (void)engine.search(SearchRequest{after, limits, SearchHistoryView{std::span<const Position>(history)}});
    });
}

// {
//   責務: [test_repetition_history_core_adjudication: 千日手が成立する履歴の末尾で、minimax の千日手判定を通って合法手を返すことを確かめる],
//   処理: [
//     1: 銀の往復（3i4h, 7a6b, 4h3i, 6b7a）を 3 回指して 13 局面の履歴を作り、初期局面が 4 回出ることを Core で確かめる
//     2: 末尾の一手前までの 12 局面を要求にし、depth 1 の探索で合法手を返すことを確かめる
//   ]
// }
void test_repetition_history_core_adjudication() {
    const std::vector<std::string> cycle{"3i4h", "7a6b", "4h3i", "6b7a"};
    std::vector<std::string> plies;
    for (int round = 0; round < 3; ++round) {
        plies.insert(plies.end(), cycle.begin(), cycle.end());
    }
    const std::vector<Position> full = play_usi({Position::startpos()}, plies);
    assert(full.size() == 13);
    assert(adjudicate_repetition(full).status == RepetitionStatus::Draw);

    // 12 局面の履歴は同一局面が 3 回までなので、千日手ではない
    const std::vector<Position> partial(full.begin(), full.end() - 1);
    assert(adjudicate_repetition(partial).status == RepetitionStatus::None);

    CemEngineConfig config;
    config.minimax_depth = 1;
    CrossEntropyMethodEngine engine(config);
    SearchLimits limits;
    limits.node_limit = 200;
    const SearchResult result =
        engine.search(SearchRequest{partial.back(), limits, SearchHistoryView{std::span<const Position>(partial)}});
    assert(contains_move(generate_legal_moves(partial.back()), result.best_move));
    assert(result.nodes > 0);
}

/*
{
  "責務": { "is_mating_move": "指した後の局面が Core で詰みになり、勝者が指した側かを判定する" },
  "引数": { "position": "指す前の局面", "move": "指す手" },
  "戻り値": { "mating": "詰みの手なら true" }
}
*/
bool is_mating_move(const Position& position, const Move& move) {
    const TerminalPositionResult after = adjudicate_terminal_position(position.after_move(move));
    return after.status == TerminalPositionStatus::Checkmate && after.winner == position.side_to_move();
}

/*
{
  "責務": { "test_mate_sign_opposes_mated_side": "詰みの手の評価は手番側で正の詰み点になり、詰まされる側の視点では負になることを確かめる" },
  "処理": [
    "先手が詰ませる局面で深さ 1 の探索をし、最良手が詰みの手で評価が kMateScore - 1 になることを確かめる（根の評価は子の値の符号反転なので、詰まされた側の子は負）",
    "最良手を指した後の局面は Core で詰みと判定され、勝者は手番側、敗者は相手になることを確かめる。根が終端の探索は指さずに返る",
    "色と盤を 180 度反転した局面（後手が詰ませる）でも、手番側の評価は同じ正の詰み点になることを確かめる"
  ],
  "補足": ["詰みの手は成りの有無などで複数ありうるため、手の一致ではなく詰みであることで判定する（#487）"]
}
*/
void test_mate_sign_opposes_mated_side() {
    CemEngineConfig config;
    config.minimax_depth = 1;
    SearchLimits limits;
    limits.node_limit = 500;

    // 先手の 4c の金と 5c の歩で、後手玉（5a）を詰ませられる局面
    const Position mating = Position::from_sfen("4k4/9/4PG3/9/9/9/9/9/4K4 b - 1");
    CrossEntropyMethodEngine engine(config);
    const SearchResult result = engine.search(mating, limits);
    assert(is_mating_move(mating, result.best_move));
    assert(result.score_cp == kadoka::alpha_beta::kMateScore - 1);

    // 最良手を指した後は詰みで、勝者は手番側（先手）、敗者は相手（後手）
    const Position mated = mating.after_move(result.best_move);
    const TerminalPositionResult terminal = adjudicate_terminal_position(mated);
    assert(terminal.status == TerminalPositionStatus::Checkmate);
    assert(terminal.winner == Color::Black);
    assert(terminal.loser == Color::White);
    // 根が終端の探索は指さずに返り、ノードも使わない
    const SearchResult after = engine.search(mated, limits);
    assert(after.nodes == 0);
    assert(after.info.find("stop=terminal") != std::string::npos);

    // 色と盤を 180 度反転した局面（後手が詰ませる）。手番側の詰み点は同じ正の値になる
    const Position mirrored = Position::from_sfen("4k4/9/9/9/9/9/3gp4/9/4K4 w - 1");
    CrossEntropyMethodEngine mirror_engine(config);
    const SearchResult mirror_result = mirror_engine.search(mirrored, limits);
    assert(is_mating_move(mirrored, mirror_result.best_move));
    assert(mirror_result.score_cp == kadoka::alpha_beta::kMateScore - 1);
    const TerminalPositionResult mirror_terminal =
        adjudicate_terminal_position(mirrored.after_move(mirror_result.best_move));
    assert(mirror_terminal.winner == Color::White);
    assert(mirror_terminal.loser == Color::Black);
}

/*
{
  "責務": { "test_mate_sign_negative_for_mated_side_at_depth_two": "深さ 2 の探索で、手番側が相手の詰みを防げない局面では評価が負の詰み点になることを確かめる" },
  "処理": [
    "先手玉（1i）は後手の飛（9h）が 1h・2h を押さえ、もう一つの後手の飛（8a）が 8i へ回ると詰む局面を使う",
    "先手の合法手は玉の 2i と歩の 5f の 2 通りだけで、どちらの後にも後手は 8a8i で詰ませられることを Core で確かめる",
    "深さ 2 の探索の評価が負で、符号が詰まされる側（手番側）に反対であることを確かめる"
  ],
  "補足": ["評価値の具体的な大きさは探索の手数補正に依存するため、符号と詰み点の範囲で確かめる（#487）"]
}
*/
void test_mate_sign_negative_for_mated_side_at_depth_two() {
    // 先手玉 1i。後手の飛 9h が 1h・2h を押さえ、飛 8a が 8i へ回れば詰む
    const Position doomed = Position::from_sfen("1r2k4/9/9/9/9/9/4P4/r8/8K b - 1");
    assert(adjudicate_terminal_position(doomed).status == TerminalPositionStatus::Ongoing);

    // 先手のどの合法手の後でも、後手は詰みの手を持つことを Core で確かめる
    const std::vector<Move> black_moves = generate_legal_moves(doomed);
    assert(black_moves.size() == 2);
    for (const Move& black_move : black_moves) {
        const Position after_black = doomed.after_move(black_move);
        bool white_has_mate = false;
        for (const Move& white_move : generate_legal_moves(after_black)) {
            white_has_mate = white_has_mate || is_mating_move(after_black, white_move);
        }
        assert(white_has_mate);
    }

    CemEngineConfig config;
    config.minimax_depth = 2;
    SearchLimits limits;
    limits.node_limit = 2000;
    CrossEntropyMethodEngine engine(config);
    const SearchResult result = engine.search(doomed, limits);
    assert(contains_move(black_moves, result.best_move));
    assert(result.score_cp < 0);
    assert(result.score_cp <= -(kadoka::alpha_beta::kMateScore - 10));
}

// {
//   責務: [test_registry_registration: Registry への登録、config hash、重複登録の拒否を確かめる],
//   処理: [1: 登録して ID を検索 2: 設定を変えると hash と ID が変わる 3: 同じ設定の再登録が例外]
// }
void test_registry_registration() {
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_cem_participant(registry);
    assert(registered.family == "pure_cross_entropy_method");
    assert(registered.model_id == "pure_cross_entropy_method");
    assert(registered.kind == kadoka::best::ParticipantKind::classical);
    assert(registered.layer == kadoka::best::LayerType::raw);
    assert(registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(make_cem_participant().id == registered.id);

    CemEngineConfig other;
    other.distribution.seed = 99;
    const kadoka::best::Participant different = make_cem_participant(other);
    assert(different.search_config_hash != registered.search_config_hash);
    assert(!(different.id == registered.id));
    assert(kadoka::best::validate_participant(registered).empty());

    CemEngineConfig adapt_off;
    adapt_off.distribution.adapt_distribution = false;
    assert(make_cem_participant(adapt_off).id != registered.id);

    expect_throws([&] { (void)register_cem_participant(registry); });
}

// {
//   責務: [test_league_harness: ai_league の計画どおりに 2 個体が対局し、不正手が 0 であることを確かめる],
//   処理: [1: 個体 2 件（適応と一様）を登録 2: 往復 2 局を短い上限で対局 3: ログと不正手 0 を確かめる]
// }
void test_league_harness() {
    CemEngineConfig adaptive;
    adaptive.default_node_limit = 300;
    CemEngineConfig uniform = adaptive;
    uniform.distribution.adapt_distribution = false;
    CrossEntropyMethodEngine first(adaptive);
    CrossEntropyMethodEngine second(uniform);
    const std::vector<LeagueEntrant> entrants{{make_cem_participant(adaptive), &first},
                                              {make_cem_participant(uniform), &second}};
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 200;
    limits.white_search.node_limit = 200;
    limits.max_plies = 12;
    const LeagueRun run = run_cem_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_cross_entropy_method") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
    expect_throws([&] { (void)run_cem_league({entrants.front()}, {}, limits, Position::startpos()); });
}

// {
//   責務: [test_fixed_seed_match_against_uniform_control: 固定 seed の同予算対局で、適応分布と一様標本の対照群の記録を出し、合法性と再現性を確かめる],
//   処理: [
//     1: 適応分布と一様標本を同じ node 上限で 2 回ずつ対局させる
//     2: 不正手が 0、2 回の結果が一致することを確かめる
//     3: 勝敗・手数・ノード数の記録を標準出力へ出す
//   ]
// }
void test_fixed_seed_match_against_uniform_control() {
    CemEngineConfig adaptive;
    adaptive.default_node_limit = 400;
    adaptive.distribution.seed = 1;
    CemEngineConfig uniform = adaptive;
    uniform.distribution.adapt_distribution = false;

    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 400;
    limits.white_search.node_limit = 400;
    limits.max_plies = 16;

    LeagueRun runs[2];
    for (LeagueRun& run : runs) {
        CrossEntropyMethodEngine first(adaptive);
        CrossEntropyMethodEngine second(uniform);
        const std::vector<LeagueEntrant> entrants{{make_cem_participant(adaptive), &first},
                                                  {make_cem_participant(uniform), &second}};
        run = run_cem_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    }
    assert(runs[0].games.size() == runs[1].games.size());
    for (std::size_t index = 0; index < runs[0].games.size(); ++index) {
        const LeagueGameLog& left = runs[0].games[index];
        const LeagueGameLog& right = runs[1].games[index];
        assert(left.black_illegal == 0 && left.white_illegal == 0);
        assert(right.black_illegal == 0 && right.white_illegal == 0);
        assert(left.result == right.result);
        assert(left.plies == right.plies);
        std::cout << "match " << left.match_id << " black=" << left.black_id << " white=" << left.white_id
                  << " result=" << left.result << " plies=" << left.plies << '\n';
    }
}

} // namespace

int main() {
    test_config_validation();
    test_elite_count();
    test_distribution_sums_to_one();
    test_degenerate_distribution();
    test_uniform_control_keeps_distribution();
    test_synthetic_fixture_finds_best_arm();
    test_sign_inversion();
    test_scorer_stop_keeps_best_so_far();
    test_duplicates_are_not_evaluations();
    test_ties_prefer_smaller_index();
    test_seed_is_deterministic();
    test_rejects_invalid_arguments();
    test_engine_returns_legal_move_with_budget();
    test_engine_info_records_trace();
    test_engine_time_limit_falls_back();
    test_cancel_api();
    test_history_request();
    test_repetition_history_core_adjudication();
    test_mate_sign_opposes_mated_side();
    test_mate_sign_negative_for_mated_side_at_depth_two();
    test_registry_registration();
    test_league_harness();
    test_fixed_seed_match_against_uniform_control();
    return 0;
}
