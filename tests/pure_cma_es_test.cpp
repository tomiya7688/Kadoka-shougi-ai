#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/pure_cma_es/cma_engine.hpp"
#include "kadoka/pure_cma_es/cma_es.hpp"
#include "kadoka/pure_cma_es/cma_training.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using kadoka::pure_cma_es::CmaEsConfig;
using kadoka::pure_cma_es::CmaEsOptimizer;
using kadoka::pure_cma_es::LinearFeatureEvaluator;
using kadoka::pure_cma_es::PureCmaEsEngine;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [expect_invalid: 関数が std::invalid_argument を投げることを確かめる],
//   処理: [1: 関数を呼ぶ] [2: invalid_argument が出なければ失敗にする],
//   引数: [action: 呼び出す処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [投げなければruntime_error]
// }
void expect_invalid(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [same_move: 2つの指し手が同じかを判定する],
//   処理: [1: 移動元・移動先・打つ駒・成りを比べる],
//   引数: [a: 比較する手] [b: 比較する手],
//   戻り値: [same: 同じ手ならtrue],
//   エラー: [なし]
// }
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [is_legal_move: 指し手が局面の合法手の一つかを判定する],
//   処理: [1: 合法手を生成する] [2: 同じ手があるか探す],
//   引数: [position: 局面] [move: 判定する手],
//   戻り値: [legal: 合法手ならtrue],
//   エラー: [なし]
// }
bool is_legal_move(const Position& position, const Move& move) {
    for (const auto& legal : kadoka::shogi::generate_legal_moves(position)) {
        if (same_move(legal, move)) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [sphere_fitness: 目標点に近いほど高い評価値を返す（テスト用の目的関数）],
//   処理: [1: 目標との二乗距離の負値を合計する],
//   引数: [x: 候補] [target: 目標点],
//   戻り値: [fitness: 評価値（大きいほど良い）],
//   エラー: [なし]
// }
double sphere_fitness(const std::vector<double>& x, const std::vector<double>& target) {
    double sum = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        sum += (x[i] - target[i]) * (x[i] - target[i]);
    }
    return -sum;
}

// {
//   責務: [run_generations: 目標点の目的関数でCMA-ESを指定世代だけ回す],
//   処理: [1: 候補を標本抽出する] [2: 評価値を計算する] [3: tellで更新する] [4: 指定世代まで繰り返す],
//   引数: [optimizer: 最適化器] [target: 目標点] [generations: 世代数],
//   戻り値: [],
//   副作用: [最適化器の状態を進める],
//   エラー: [なし]
// }
void run_generations(CmaEsOptimizer& optimizer, const std::vector<double>& target, int generations) {
    for (int g = 0; g < generations; ++g) {
        const auto candidates = optimizer.ask();
        std::vector<double> fitness;
        for (const auto& x : candidates) {
            fitness.push_back(sphere_fitness(x, target));
        }
        optimizer.tell(candidates, fitness);
    }
}

// {
//   責務: [test_lambda_and_mu: 候補数 lambda = 4 + floor(3 ln d) と上位数 mu = floor(lambda/2) を確かめる],
//   処理: [1: 次元1・2・3・8で lambda と mu を比べる] [2: ask が lambda 個の候補を返すことを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_lambda_and_mu() {
    const std::vector<std::pair<std::size_t, std::size_t>> expected = {{1, 4}, {2, 6}, {3, 7}, {8, 10}};
    for (const auto& [dimension, lambda] : expected) {
        CmaEsConfig config;
        config.initial_mean.assign(dimension, 0.0);
        CmaEsOptimizer optimizer(config);
        require(optimizer.dimension() == dimension, "dimension must match the config");
        require(optimizer.lambda() == lambda, "lambda must be 4 + floor(3 ln d)");
        require(optimizer.mu() == lambda / 2, "mu must be floor(lambda / 2)");
        require(optimizer.ask().size() == lambda, "ask must return lambda candidates");
    }
}

// {
//   責務: [test_converges_on_sphere: 目標点へ収束することを確かめる],
//   処理: [1: 3次元の二乗距離を目的関数にして150世代回す] [2: 平均が目標点の近くに来ることを確かめる] [3: step size が有限で正のままであることを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_converges_on_sphere() {
    CmaEsConfig config;
    config.initial_mean = {0.0, 0.0, 0.0};
    config.sigma = 0.5;
    config.seed = 12345;
    CmaEsOptimizer optimizer(config);
    const std::vector<double> target = {0.5, -0.3, 0.2};
    run_generations(optimizer, target, 150);
    double distance_sq = 0.0;
    for (std::size_t i = 0; i < target.size(); ++i) {
        distance_sq += (optimizer.mean()[i] - target[i]) * (optimizer.mean()[i] - target[i]);
    }
    require(std::sqrt(distance_sq) < 1e-3, "mean must converge near the target");
    require(optimizer.sigma() > 0.0 && std::isfinite(optimizer.sigma()), "sigma must stay positive and finite");
    require(optimizer.generation() == 150, "generation must count completed tells");
}

// {
//   責務: [test_covariance_stays_symmetric: 更新後の共分散行列が対称で有限であることを確かめる],
//   処理: [1: 数世代回す] [2: 対称性と有限性を比べる],
//   エラー: [条件を外すとruntime_error]
// }
void test_covariance_stays_symmetric() {
    CmaEsConfig config;
    config.initial_mean = {0.2, -0.4};
    config.sigma = 0.3;
    config.seed = 7;
    CmaEsOptimizer optimizer(config);
    run_generations(optimizer, {1.0, 1.0}, 30);
    const auto& c = optimizer.covariance();
    require(c.size() == 4, "covariance must be d by d");
    require(std::fabs(c[1] - c[2]) < 1e-12, "covariance must be symmetric");
    for (const double value : c) {
        require(std::isfinite(value), "covariance must be finite");
    }
}

// {
//   責務: [test_deterministic_same_seed: 同じseedと同じ評価値なら同じ状態になることを確かめる],
//   処理: [1: 同じ設定の2つの最適化器を同じ評価で回す] [2: 平均・step size・共分散が完全に一致することを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_deterministic_same_seed() {
    CmaEsConfig config;
    config.initial_mean = {0.1, 0.2, -0.1};
    config.seed = 99;
    CmaEsOptimizer first(config);
    CmaEsOptimizer second(config);
    run_generations(first, {0.4, 0.0, -0.2}, 40);
    run_generations(second, {0.4, 0.0, -0.2}, 40);
    require(first.mean() == second.mean(), "same seed must give the same mean");
    require(first.covariance() == second.covariance(), "same seed must give the same covariance");
    require(first.sigma() == second.sigma(), "same seed must give the same sigma");
}

// {
//   責務: [test_order_of_candidates_does_not_matter: 候補と評価値の並びを入れ替えても結果が同じことを確かめる],
//   処理: [1: 同じ候補を2つの順序で tell する（評価値は相異なる）] [2: 平均が一致することを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_order_of_candidates_does_not_matter() {
    CmaEsConfig config;
    config.initial_mean = {0.0, 0.0};
    config.seed = 3;
    CmaEsOptimizer first(config);
    CmaEsOptimizer second(config);
    const auto candidates = first.ask();
    std::vector<double> fitness;
    for (std::size_t k = 0; k < candidates.size(); ++k) {
        fitness.push_back(static_cast<double>(k) * 0.5 - 1.0);
    }
    // 逆順に並べ直した候補と評価値
    std::vector<std::vector<double>> reversed_candidates(candidates.rbegin(), candidates.rend());
    std::vector<double> reversed_fitness(fitness.rbegin(), fitness.rend());
    first.tell(candidates, fitness);
    second.tell(reversed_candidates, reversed_fitness);
    require(first.mean() == second.mean(), "candidate order must not change the update");
}

// {
//   責務: [test_mean_update_is_weighted_recombination: 1世代後の平均が上位 mu 個の対数重み付き平均と一致することを確かめる（Issue #486）],
//   処理: [1: 2次元（lambda=6, mu=3）で候補を標本抽出する] [2: 評価値を順位がずれるように与える] [3: 重み log(mu+0.5)-log(i) を正規化して期待平均を作る] [4: tell 後の平均と期待平均を比べる],
//   エラー: [条件を外すとruntime_error]
// }
void test_mean_update_is_weighted_recombination() {
    CmaEsConfig config;
    config.initial_mean = {0.5, -0.5};
    config.sigma = 0.2;
    config.seed = 7;
    CmaEsOptimizer optimizer(config);
    require(optimizer.lambda() == 6 && optimizer.mu() == 3, "this test assumes lambda=6 and mu=3 for d=2");
    const auto candidates = optimizer.ask();
    // 評価値の順位は 1 > 5 > 2 > 4 > 0 > 3 の順（インデックスと一致しない並び）
    const std::vector<double> fitness = {1.0, 5.0, 3.0, 0.0, 2.0, 4.0};
    const std::vector<std::size_t> top = {1, 5, 2};
    std::vector<double> weights;
    double weight_sum = 0.0;
    for (std::size_t i = 0; i < top.size(); ++i) {
        weights.push_back(std::log(3.5) - std::log(static_cast<double>(i) + 1.0));
        weight_sum += weights.back();
    }
    std::vector<double> expected(2, 0.0);
    for (std::size_t i = 0; i < top.size(); ++i) {
        for (std::size_t j = 0; j < 2; ++j) {
            expected[j] += (weights[i] / weight_sum) * candidates[top[i]][j];
        }
    }
    optimizer.tell(candidates, fitness);
    require(optimizer.generation() == 1, "one tell must count one generation");
    for (std::size_t j = 0; j < 2; ++j) {
        require(std::fabs(optimizer.mean()[j] - expected[j]) < 1e-9,
                "mean must be the log-weighted recombination of the top mu candidates");
    }
}

// {
//   責務: [test_tie_break_uses_candidate_index: 評価値が全て同点のとき番号の小さい候補を上位として扱うことを確かめる（Issue #486）],
//   処理: [1: 全候補の評価値を0にして tell する] [2: 平均が候補0・1・2の重み付き平均と一致することを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_tie_break_uses_candidate_index() {
    CmaEsConfig config;
    config.initial_mean = {0.0, 0.0};
    config.sigma = 0.2;
    config.seed = 11;
    CmaEsOptimizer optimizer(config);
    const auto candidates = optimizer.ask();
    const std::vector<double> fitness(candidates.size(), 0.0);
    optimizer.tell(candidates, fitness);
    const double weight_sum = std::log(3.5) + (std::log(3.5) - std::log(2.0)) + (std::log(3.5) - std::log(3.0));
    for (std::size_t j = 0; j < 2; ++j) {
        double expected = 0.0;
        for (std::size_t i = 0; i < 3; ++i) {
            expected += ((std::log(3.5) - std::log(static_cast<double>(i) + 1.0)) / weight_sum) * candidates[i][j];
        }
        require(std::fabs(optimizer.mean()[j] - expected) < 1e-9,
                "equal fitness must favour the smaller candidate index");
    }
}

// {
//   責務: [test_checkpoint_round_trip: チェックポイントから復元した最適化器が、保存時と同じ続きを出すことを確かめる],
//   処理: [1: 5世代回して保存し復元する] [2: 両方から同じ候補列を得ることを確かめる] [3: 同じ評価で更新した後の状態も一致することを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_checkpoint_round_trip() {
    CmaEsConfig config;
    config.initial_mean = {0.3, -0.2};
    config.sigma = 0.2;
    config.seed = 2026;
    CmaEsOptimizer original(config);
    run_generations(original, {0.9, 0.1}, 5);
    const std::string text = original.serialize();
    CmaEsOptimizer restored = CmaEsOptimizer::deserialize(text);
    require(restored.generation() == original.generation(), "restored generation must match");
    require(restored.serialize() == text, "serialize must be stable after a round trip");
    const auto from_original = original.ask();
    const auto from_restored = restored.ask();
    require(from_original == from_restored, "restored optimizer must draw the same candidates");
    run_generations(original, {0.9, 0.1}, 3);
    run_generations(restored, {0.9, 0.1}, 3);
    require(original.mean() == restored.mean(), "continued runs must match after restore");
    require(original.covariance() == restored.covariance(), "continued covariance must match after restore");
}

// {
//   責務: [test_checkpoint_rejects_bad_text: 壊れたチェックポイントを拒否することを確かめる],
//   処理: [1: ヘッダ・バージョン・項目の順・個数・数値の欠落を与える] [2: すべて invalid_argument になることを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_checkpoint_rejects_bad_text() {
    CmaEsConfig config;
    config.initial_mean = {0.0, 0.0};
    const std::string good = CmaEsOptimizer(config).serialize();
    expect_invalid([]() { static_cast<void>(CmaEsOptimizer::deserialize("")); }, "empty checkpoint must be rejected");
    expect_invalid(
        [&good]() {
            std::string bad = good;
            bad.replace(0, bad.find('\t'), "OTHER_HEADER_NAME");
            static_cast<void>(CmaEsOptimizer::deserialize(bad));
        },
        "wrong header must be rejected");
    expect_invalid(
        [&good]() {
            std::string bad = good;
            const auto pos = bad.find("mean\t");
            bad.replace(pos + 5, 3, "x.y");
            static_cast<void>(CmaEsOptimizer::deserialize(bad));
        },
        "non-numeric mean must be rejected");
    expect_invalid(
        [&good]() {
            std::string bad = good;
            const auto pos = bad.find("covariance\t");
            bad.insert(pos + 11, "1.0 ");
            static_cast<void>(CmaEsOptimizer::deserialize(bad));
        },
        "wrong covariance count must be rejected");
}

// {
//   責務: [test_rejects_invalid_input: 不正な設定と評価値を拒否することを確かめる],
//   処理: [1: 空の平均・step size 0・評価値の個数違い・非有限の評価値を与える] [2: すべて invalid_argument になることを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_rejects_invalid_input() {
    expect_invalid([]() { CmaEsOptimizer optimizer(CmaEsConfig{}); }, "empty mean must be rejected");
    expect_invalid(
        []() {
            CmaEsConfig config;
            config.initial_mean = {0.0};
            config.sigma = 0.0;
            CmaEsOptimizer optimizer(config);
        },
        "zero sigma must be rejected");
    expect_invalid(
        []() {
            CmaEsConfig config;
            config.initial_mean = {0.0, 0.0};
            CmaEsOptimizer optimizer(config);
            const auto candidates = optimizer.ask();
            optimizer.tell(candidates, {1.0});
        },
        "fitness count mismatch must be rejected");
    expect_invalid(
        []() {
            CmaEsConfig config;
            config.initial_mean = {0.0, 0.0};
            CmaEsOptimizer optimizer(config);
            const auto candidates = optimizer.ask();
            std::vector<double> fitness(candidates.size(), 0.0);
            fitness[0] = std::nan("");
            optimizer.tell(candidates, fitness);
        },
        "non-finite fitness must be rejected");
}

// {
//   責務: [test_engine_name_and_weights: Registry IDと重みの検証を確かめる],
//   処理: [1: 名前が pure_cma_es か確かめる] [2: 重みの個数違いを拒否することを確かめる] [3: 基準重みの個数が特徴量数と一致することを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_engine_name_and_weights() {
    PureCmaEsEngine engine(kadoka::pure_cma_es::reference_weights());
    require(engine.name() == "pure_cma_es", "engine name must be the registry id");
    require(kadoka::pure_cma_es::reference_weights().size() == kadoka::pure_cma_es::kFeatureCount,
            "reference weights must match the feature count");
    expect_invalid([]() { PureCmaEsEngine bad(std::vector<double>{1.0}); }, "weight count mismatch must be rejected");
    expect_invalid([]() { PureCmaEsEngine bad(std::vector<double>{1.0, std::nan("")}); },
                   "non-finite weight must be rejected");
}

// {
//   責務: [test_evaluator_sign_follows_side_to_move: 手番側の視点で評価値の符号が変わることを確かめる],
//   処理: [1: 黒の持ち駒に飛車がある局面を、黒手番と白手番で評価する] [2: 符号が反転することを確かめる] [3: 初期局面が0であることを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_evaluator_sign_follows_side_to_move() {
    const LinearFeatureEvaluator evaluator({1.0, 0.0});
    const Position black_to_move = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b R 1");
    const Position white_to_move = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w R 1");
    const int black_score = evaluator.evaluate(black_to_move);
    const int white_score = evaluator.evaluate(white_to_move);
    require(black_score > 0, "black with an extra rook must score positive for black");
    require(black_score == -white_score, "the same position must flip sign with the side to move");
    require(evaluator.evaluate(Position::startpos()) == 0, "the start position must be balanced");
}

// {
//   責務: [test_engine_returns_legal_move: 探索結果が合法手であり、同じ条件で決定的であることを確かめる],
//   処理: [1: 初期局面を深さ2・ノード上限つきで探索する] [2: 最善手が合法手であることを確かめる] [3: 同じ条件でもう一度探索し、結果が一致することを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_engine_returns_legal_move() {
    PureCmaEsEngine engine(kadoka::pure_cma_es::reference_weights());
    const Position position = Position::startpos();
    SearchLimits limits;
    limits.depth_limit = 2u;
    limits.node_limit = 50000u;
    const auto first = engine.search(position, limits);
    require(is_legal_move(position, first.best_move), "engine move must be legal");
    require(first.info == "pure_cma_es stop=depth", "info must carry the registry id and the stop reason");
    const auto second = engine.search(position, limits);
    require(same_move(first.best_move, second.best_move) && first.score_cp == second.score_cp &&
                first.nodes == second.nodes,
            "same position and limits must give the same result");
    require(first.nodes <= 50000u + 1000u, "node usage must stay near the node limit");
}

// {
//   責務: [test_engine_time_limit_still_legal: 時間上限が極端に短くても合法手を返すことを確かめる],
//   処理: [1: 時間上限を1msにして初期局面を探索する] [2: 返した手が合法手であることを確かめる（探索が間に合わなければ fallback）],
//   エラー: [条件を外すとruntime_error]
// }
void test_engine_time_limit_still_legal() {
    PureCmaEsEngine engine(kadoka::pure_cma_es::reference_weights());
    const Position position = Position::startpos();
    SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(1);
    const auto result = engine.search(position, limits);
    require(is_legal_move(position, result.best_move), "time-limited move must be legal");
}

// {
//   責務: [test_engine_rejects_zero_limits: 上限が0のときに例外を投げることを確かめる],
//   処理: [1: ノード上限0で探索する] [2: invalid_argument になることを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_engine_rejects_zero_limits() {
    PureCmaEsEngine engine(kadoka::pure_cma_es::reference_weights());
    SearchLimits limits;
    limits.node_limit = 0u;
    expect_invalid([&engine, &limits]() { static_cast<void>(engine.search(Position::startpos(), limits)); },
                   "zero node limit must be rejected");
}

using kadoka::pure_cma_es::MatchBudget;

// {
//   責務: [small_budget: テスト用の小さな固定予算を返す],
//   処理: [1: 深さ1・ノード200・最大30手にする（時間は使わず再現可能）],
//   引数: [],
//   戻り値: [budget: 予算],
//   エラー: [なし]
// }
MatchBudget small_budget() {
    MatchBudget budget;
    budget.depth = 1;
    budget.node_limit = 200;
    budget.max_plies = 30;
    return budget;
}

// {
//   責務: [test_engine_stop_reasons: 停止理由が info に入ることを確かめる],
//   処理: [1: 深さ上限で止まる探索と、ノード上限で止まる探索の info を確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_engine_stop_reasons() {
    PureCmaEsEngine engine(kadoka::pure_cma_es::reference_weights());
    const Position position = Position::startpos();
    SearchLimits depth_limits;
    depth_limits.depth_limit = 2u;
    depth_limits.node_limit = 100000u;
    const auto by_depth = engine.search(position, depth_limits);
    require(by_depth.info == "pure_cma_es stop=depth" && by_depth.depth == 2u, "depth stop must be reported");
    SearchLimits node_limits;
    node_limits.depth_limit = 6u;
    node_limits.node_limit = 300u;
    const auto by_nodes = engine.search(position, node_limits);
    require(by_nodes.info == "pure_cma_es stop=nodes", "node stop must be reported");
    require(is_legal_move(position, by_nodes.best_move), "node-limited move must be legal");
    require(by_nodes.nodes <= 300u + 1000u, "nodes must stay near the limit");
}

// {
//   責務: [test_engine_cancel_before_search: 探索の前の中断要求で合法な fallback を返すことを確かめる],
//   処理: [1: 中断を要求して探索する] [2: 解除すると通常の探索に戻ることを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_engine_cancel_before_search() {
    PureCmaEsEngine engine(kadoka::pure_cma_es::reference_weights());
    const Position position = Position::startpos();
    SearchLimits limits;
    limits.depth_limit = 3u;
    engine.request_cancel();
    require(engine.cancel_requested(), "cancel flag must be set");
    const auto cancelled = engine.search(position, limits);
    require(cancelled.info == "pure_cma_es stop=cancel", "cancel stop must be reported");
    require(is_legal_move(position, cancelled.best_move), "cancelled search must return a legal fallback");
    require(cancelled.depth == 0u && cancelled.nodes == 0u, "no search work after an early cancel");
    engine.clear_cancel();
    const auto normal = engine.search(position, limits);
    require(normal.info == "pure_cma_es stop=depth" && normal.depth == 3u, "search must work after clear_cancel");
}

// {
//   責務: [test_engine_cancel_during_search: 探索中の別スレッドからの中断で時間上限なしでも止まることを確かめる],
//   処理: [1: 別スレッドが少し待ってから中断を要求する] [2: 長い探索が合法手を返して終わることを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_engine_cancel_during_search() {
    PureCmaEsEngine engine(kadoka::pure_cma_es::reference_weights());
    const Position position = Position::startpos();
    SearchLimits limits;
    limits.depth_limit = 60u;
    limits.node_limit = 1ULL << 40;
    std::thread canceller([&engine]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        engine.request_cancel();
    });
    const auto started = std::chrono::steady_clock::now();
    const auto result = engine.search(position, limits);
    canceller.join();
    const auto elapsed = std::chrono::steady_clock::now() - started;
    require(result.info == "pure_cma_es stop=cancel", "mid-search cancel must be reported");
    require(is_legal_move(position, result.best_move), "mid-search cancel must return a legal move");
    require(elapsed < std::chrono::seconds(20), "cancel must stop the search promptly");
}

// {
//   責務: [test_repetition_and_perpetual_check_games: 千日手・連続王手になりうる局面で不正な手が出ず、Coreの判定と一致することを確かめる],
//   処理: [
//     1: 玉だけの局面と、飛車の王手が続きうる局面を、PureCmaEsEngine 同士で指す
//     2: 不正な手が0であり、手数上限か決着で終わることを確かめる
//     3: 千日手・連続王手の終局なら、Core の adjudicate_repetition と同じ判定になることを確かめる
//   ],
//   エラー: [条件を外すとruntime_error]
// }
void test_repetition_and_perpetual_check_games() {
    const std::vector<std::string> sfens = {"4k4/9/9/9/9/9/9/9/4K4 b - 1", "4k4/5R3/9/9/9/9/9/9/K8 b - 1",
                                            "4k4/9/9/9/9/9/9/9/4K4 w - 1"};
    for (const std::string& sfen : sfens) {
        PureCmaEsEngine black(kadoka::pure_cma_es::reference_weights());
        PureCmaEsEngine white(kadoka::pure_cma_es::reference_weights());
        const Position initial = Position::from_sfen(sfen);
        kadoka::shogi::runtime::MatchLimits limits;
        limits.black_search.depth_limit = 2u;
        limits.black_search.node_limit = 2000u;
        limits.white_search = limits.black_search;
        limits.max_plies = 80;
        const auto result = kadoka::shogi::runtime::run_headless_match(black, white, initial, limits);
        require(result.black_illegal_outputs == 0 && result.white_illegal_outputs == 0,
                "engine must not output illegal moves in repetition-prone positions: " + sfen);
        require(result.outcome.reason != kadoka::shogi::runtime::GameEndReason::EngineAttemptLimit,
                "engine must always return a playable move: " + sfen);
        std::vector<Position> history{initial};
        for (const Move& move : result.accepted_moves) {
            history.push_back(history.back().after_move(move));
        }
        const auto repetition = kadoka::shogi::adjudicate_repetition(history);
        if (result.outcome.reason == kadoka::shogi::runtime::GameEndReason::Repetition) {
            require(repetition.status == kadoka::shogi::RepetitionStatus::Draw,
                    "repetition must follow the Core verdict");
        }
        if (result.outcome.reason == kadoka::shogi::runtime::GameEndReason::PerpetualCheckViolation) {
            const bool black_loses = repetition.status == kadoka::shogi::RepetitionStatus::BlackLosesPerpetualCheck;
            const bool white_loses = repetition.status == kadoka::shogi::RepetitionStatus::WhiteLosesPerpetualCheck;
            require(black_loses || white_loses, "perpetual check must follow the Core verdict");
        }
    }
}

// {
//   責務: [test_seed_derivation_and_openings: seed導出と開始局面が決定的で、学習とheldoutで重ならないことを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_seed_derivation_and_openings() {
    using namespace kadoka::pure_cma_es;
    require(derive_seed(1, kTrainingSeedDomain, 0) == derive_seed(1, kTrainingSeedDomain, 0),
            "derive_seed is deterministic");
    require(derive_seed(1, kTrainingSeedDomain, 0) != derive_seed(1, kHeldoutSeedDomain, 0),
            "training and heldout seeds must differ");
    require(derive_seed(1, kTrainingSeedDomain, 0) != derive_seed(1, kTrainingSeedDomain, 1), "index changes the seed");
    require(make_opening(7, 4).to_sfen() == make_opening(7, 4).to_sfen(), "opening is deterministic");
    require(make_opening(7, 0).to_sfen() == Position::startpos().to_sfen(), "zero plies keeps the start position");
    require(make_opening(7, 4).to_sfen() != Position::startpos().to_sfen(), "opening moves pieces");
}

// {
//   責務: [test_paired_matches: 先後ペアの対局が決定的で、不正な手が0であることを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_paired_matches() {
    using namespace kadoka::pure_cma_es;
    const auto first = evaluate_weights(reference_weights(), small_budget(), 11, 2, 2);
    const auto second = evaluate_weights(reference_weights(), small_budget(), 11, 2, 2);
    require(first.games == 4, "two pairs make four games");
    require(first.wins == second.wins && first.draws == second.draws && first.losses == second.losses &&
                first.total_plies == second.total_plies,
            "same seed must give the same games");
    require(first.wins + first.draws + first.losses == first.games, "results must add up");
    require(first.a_illegal == 0 && first.b_illegal == 0, "no illegal outputs");
    require(first.score() >= 0.0 && first.score() <= 1.0, "score range");
    expect_invalid([]() { static_cast<void>(evaluate_weights(reference_weights(), small_budget(), 1, 0, 2)); },
                   "zero pairs must be rejected");
    MatchBudget bad = small_budget();
    bad.node_limit = 0;
    expect_invalid([&bad]() { static_cast<void>(evaluate_weights(reference_weights(), bad, 1, 1, 2)); },
                   "zero node budget must be rejected");
}

// {
//   責務: [make_train_config: テスト用の小さな学習設定を返す],
//   処理: [1: 2世代・1ペア・小さな予算にする],
//   引数: [],
//   戻り値: [config: 学習設定],
//   エラー: [なし]
// }
kadoka::pure_cma_es::TrainingConfig make_train_config() {
    kadoka::pure_cma_es::TrainingConfig config;
    config.seed = 5;
    config.generations = 2;
    config.pairs_per_candidate = 1;
    config.opening_plies = 2;
    config.budget = small_budget();
    return config;
}

// {
//   責務: [test_training_loop: 学習の経過・記録・再現性・再開を確かめる],
//   処理: [1: 学習の経過と記録を確かめる] [2: 同じ設定で同じ結果になることを確かめる] [3: 1世代＋再開が2世代と同じになることを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_training_loop() {
    using namespace kadoka::pure_cma_es;
    const TrainingConfig config = make_train_config();
    const TrainingResult first = train(config);
    require(first.history.size() == 2, "one record per generation");
    require(first.history.back().generation == 2, "generation counter advances");
    require(first.illegal_outputs == 0, "no illegal outputs while training");
    require(first.weights.size() == kFeatureCount, "weights match the feature count");
    for (const double weight : first.weights) {
        require(std::isfinite(weight), "weights are finite");
    }
    require(first.record.feature_schema == kFeatureSchemaId &&
                first.record.engine_config_version == kEngineConfigVersion &&
                first.record.checkpoint_version == kCheckpointSchemaVersion && first.record.generations == 2,
            "record keeps schema and versions");
    require(first.record.lambda == 6, "lambda for d=2 is 6");
    const std::string text = serialize_training_record(first.record);
    require(text.rfind("kadoka.pure_cma_es.record.v1\n", 0) == 0 &&
                text.find("feature_schema=pure_cma_es.features.v1") != std::string::npos &&
                text.find("seed=5") != std::string::npos,
            "record text carries schema and seed");
    require(CmaEsOptimizer::deserialize(first.checkpoint).generation() == 2, "checkpoint restores the generation");

    const TrainingResult second = train(config);
    require(first.weights == second.weights && first.checkpoint == second.checkpoint, "training is deterministic");

    TrainingConfig half = config;
    half.generations = 1;
    const TrainingResult part = train(half);
    TrainingConfig rest = config;
    rest.generations = 1;
    rest.resume_checkpoint = part.checkpoint;
    const TrainingResult resumed = train(rest);
    require(resumed.weights == first.weights, "resuming from a checkpoint reproduces the full run");

    TrainingConfig bad = config;
    bad.pairs_per_candidate = 0;
    expect_invalid([&bad]() { static_cast<void>(train(bad)); }, "zero pairs must be rejected");
    bad = config;
    bad.initial_weights = {1.0};
    expect_invalid([&bad]() { static_cast<void>(train(bad)); }, "wrong weight count must be rejected");
    bad = config;
    bad.resume_checkpoint = "broken";
    expect_invalid([&bad]() { static_cast<void>(train(bad)); }, "broken checkpoint must be rejected");
}

// {
//   責務: [test_promotion: heldout 昇格判定が margin に従い、学習と別seedで評価することを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_promotion() {
    using namespace kadoka::pure_cma_es;
    PromotionConfig config;
    config.seed = 3;
    config.budget = small_budget();
    config.pairs = 1;
    config.opening_plies = 2;
    const auto same = decide_promotion(reference_weights(), reference_weights(), config);
    require(!same.promoted && same.reason == "not_better", "equal weights are not promoted at margin 0");
    require(same.candidate_score == same.baseline_score && same.illegal_outputs == 0, "same weights give same score");
    config.margin = -2.0;
    const auto easy = decide_promotion(reference_weights(), reference_weights(), config);
    require(easy.promoted && easy.reason == "promoted", "a negative margin promotes");
    config.margin = 2.0;
    require(!decide_promotion(reference_weights(), reference_weights(), config).promoted, "a large margin blocks");
    config.margin = std::nan("");
    expect_invalid(
        [&config]() { static_cast<void>(decide_promotion(reference_weights(), reference_weights(), config)); },
        "non-finite margin must be rejected");
}

// {
//   責務: [test_baseline_comparison: 同一予算の比較が勝率・悪手率・p95時間・計算量を返し、再現できることを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_baseline_comparison() {
    using namespace kadoka::pure_cma_es;
    ComparisonConfig config;
    config.seed = 9;
    config.pairs = 2;
    config.opening_plies = 2;
    config.budget = small_budget();
    const std::vector<double> trained = {1.0, 0.5};
    const auto first = compare_with_baseline(trained, reference_weights(), config);
    const auto second = compare_with_baseline(trained, reference_weights(), config);
    require(first.trained.games == 4 && first.baseline.games == 4, "four games each");
    require(first.trained.wins == first.baseline.losses && first.trained.losses == first.baseline.wins,
            "wins mirror losses");
    require(std::abs(first.trained.win_rate + first.baseline.win_rate - 1.0) < 1e-12, "win rates add to one");
    require(first.trained.moves + first.baseline.moves > 0 && first.trained.nodes > 0 && first.baseline.nodes > 0,
            "moves and nodes are counted");
    require(first.trained.bad_move_rate >= 0.0 && first.trained.bad_move_rate <= 1.0 &&
                first.baseline.bad_moves <= first.baseline.moves,
            "bad move rate range");
    require(first.trained.p95_ms >= 0.0 && first.trained.p95_ms >= 0.0 && first.trained.mean_ms >= 0.0,
            "time metrics are non-negative");
    require(first.trained.illegal_outputs == 0 && first.baseline.illegal_outputs == 0, "no illegal outputs");
    require(first.trained.wins == second.trained.wins && first.trained.moves == second.trained.moves &&
                first.trained.bad_moves == second.trained.bad_moves && first.trained.nodes == second.trained.nodes &&
                first.baseline.nodes == second.baseline.nodes && first.baseline.bad_moves == second.baseline.bad_moves,
            "non-time metrics are reproducible");
    ComparisonConfig bad = config;
    bad.judge_depth = 1;
    expect_invalid([&]() { static_cast<void>(compare_with_baseline(trained, reference_weights(), bad)); },
                   "judge depth below 2 must be rejected");
    std::vector<double> values;
    for (int i = 1; i <= 20; ++i) {
        values.push_back(static_cast<double>(i));
    }
    require(percentile95(values) == 19.0 && percentile95({}) == 0.0 && percentile95({4.0}) == 4.0, "p95 nearest rank");
}

// {
//   責務: [test_equal_time_comparison: 同一時間予算の素材αβとの対局で、勝率・悪手率・p95時間を記録し不正手が無いことを確かめる],
//   処理: [1: 双方に同じ時間予算を与えて対戦する] [2: 指標の整合を確かめる] [3: 時間予算が無ければ拒否される]
//   エラー: [条件を外すとruntime_error]
// }
void test_equal_time_comparison() {
    using namespace kadoka::pure_cma_es;
    ComparisonConfig config;
    config.seed = 11;
    config.pairs = 2;
    config.opening_plies = 2;
    config.budget.depth = 3;
    config.budget.node_limit = 1000000; // 時間が先に効くよう大きくする（暫定値 #486）
    config.budget.time_limit_ms = 20;   // 1手20ms（暫定値 #486）
    config.budget.max_plies = 30;
    const auto result = compare_with_alpha_beta_equal_time({1.0, 0.5}, config);
    require(result.trained.games == 4 && result.baseline.games == 4, "four games each");
    require(std::abs(result.trained.win_rate + result.baseline.win_rate - 1.0) < 1e-12, "win rates add to one");
    require(result.trained.illegal_outputs == 0 && result.baseline.illegal_outputs == 0, "no illegal outputs");
    require(result.trained.moves > 0 && result.trained.nodes > 0 && result.baseline.nodes > 0,
            "moves and nodes counted");
    require(result.trained.bad_move_rate >= 0.0 && result.trained.bad_move_rate <= 1.0, "bad move rate range");
    // 1手の時間は予算に多少の余裕を足した範囲に収まる（実行環境の揺れを見込む）
    require(result.trained.p95_ms < 500.0 && result.baseline.p95_ms < 500.0, "p95 stays near the time budget");
    ComparisonConfig no_time = config;
    no_time.budget.time_limit_ms.reset();
    expect_invalid([&]() { static_cast<void>(compare_with_alpha_beta_equal_time({1.0, 0.5}, no_time)); },
                   "missing time budget must be rejected");
}

// {
//   責務: [test_feature_schema_constants: 特徴schemaと設定versionの記録が特徴数と一致することを確かめる],
//   エラー: [条件を外すとruntime_error]
// }
void test_feature_schema_constants() {
    using namespace kadoka::pure_cma_es;
    require(kFeatureNames.size() == kFeatureCount, "feature names match the feature count");
    require(!kFeatureSchemaId.empty() && kEngineConfigVersion >= 1, "schema and config versions are recorded");
}

// {
//   責務: [test_league_registration_and_log: 学習後の探索器がRegistryへ登録され、リーグの対局ログが再現できることを確かめる],
//   処理: [
//     1: 学習後・基準・固定相手を競技個体にして登録する
//     2: 総当たり6局を指して対局ログを作る
//     3: 同じ設定のログが一致し、Registry の保存形式が復元できることを確かめる
//   ],
//   エラー: [条件を外すとruntime_error]
// }
void test_league_registration_and_log() {
    using namespace kadoka::pure_cma_es;
    const TrainingResult trained = train(make_train_config());
    const auto trained_participant = make_trained_participant(trained.record);
    const auto reference_participant = make_reference_participant(small_budget());
    const auto opponent_participant = make_fixed_opponent_participant(small_budget());
    require(trained_participant.family == "pure_cma_es" && trained_participant.id.value.rfind("sha256:", 0) == 0,
            "trained participant carries the registry family and a reproducible id");
    require(trained_participant.id == make_trained_participant(trained.record).id, "participant id is reproducible");
    auto changed = trained.record;
    changed.seed += 1;
    require(make_trained_participant(changed).id != trained_participant.id, "record change changes the id");
    auto wrong_schema = trained.record;
    wrong_schema.feature_schema = "other";
    expect_invalid([&wrong_schema]() { static_cast<void>(make_trained_participant(wrong_schema)); },
                   "schema mismatch must be rejected");

    PureCmaEsEngine trained_engine(trained.weights);
    PureCmaEsEngine reference_engine(reference_weights());
    const auto opponent_engine = make_fixed_opponent();
    const std::vector<LeagueEntrant> entrants = {{trained_participant, &trained_engine},
                                                 {reference_participant, &reference_engine},
                                                 {opponent_participant, opponent_engine.get()}};
    kadoka::league::SchedulerOptions options;
    options.seed = 21;
    const LeagueRun first = run_league(entrants, options, small_budget(), 2);
    const LeagueRun second = run_league(entrants, options, small_budget(), 2);
    require(first.games.size() == 6, "three entrants make six games");
    require(first.log_text == second.log_text && first.registry_text == second.registry_text,
            "league run is reproducible");
    require(first.log_text.rfind("kadoka.pure_cma_es.game_log.v1\n", 0) == 0, "log has a version header");
    for (const auto& game : first.games) {
        require(game.black_illegal == 0 && game.white_illegal == 0, "league games have no illegal outputs");
    }
    const auto restored = kadoka::best::deserialize_registry(first.registry_text);
    require(restored.find(trained_participant.id) != nullptr && restored.find(reference_participant.id) != nullptr &&
                restored.find(opponent_participant.id) != nullptr,
            "registry text restores all entrants");
    expect_invalid([&]() { static_cast<void>(run_league({entrants[0]}, options, small_budget(), 2)); },
                   "one entrant is not a league");
    expect_invalid(
        [&]() {
            static_cast<void>(run_league({entrants[0], {reference_participant, nullptr}}, options, small_budget(), 2));
        },
        "missing engine must be rejected");
}

} // namespace

// {
//   責務: [main: CMA-ESと CMA-ES 由来のAIの回帰テストを順に実行する],
//   処理: [1: 各テストを実行する] [2: 失敗があれば理由を表示して終了コード1を返す],
//   戻り値: [exit_code: 全件成功なら0]
// }
int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"lambda_and_mu", test_lambda_and_mu},
        {"converges_on_sphere", test_converges_on_sphere},
        {"covariance_stays_symmetric", test_covariance_stays_symmetric},
        {"deterministic_same_seed", test_deterministic_same_seed},
        {"order_of_candidates_does_not_matter", test_order_of_candidates_does_not_matter},
        {"mean_update_is_weighted_recombination", test_mean_update_is_weighted_recombination},
        {"tie_break_uses_candidate_index", test_tie_break_uses_candidate_index},
        {"checkpoint_round_trip", test_checkpoint_round_trip},
        {"checkpoint_rejects_bad_text", test_checkpoint_rejects_bad_text},
        {"rejects_invalid_input", test_rejects_invalid_input},
        {"engine_name_and_weights", test_engine_name_and_weights},
        {"evaluator_sign_follows_side_to_move", test_evaluator_sign_follows_side_to_move},
        {"engine_returns_legal_move", test_engine_returns_legal_move},
        {"engine_time_limit_still_legal", test_engine_time_limit_still_legal},
        {"engine_rejects_zero_limits", test_engine_rejects_zero_limits},
        {"engine_stop_reasons", test_engine_stop_reasons},
        {"engine_cancel_before_search", test_engine_cancel_before_search},
        {"engine_cancel_during_search", test_engine_cancel_during_search},
        {"repetition_and_perpetual_check_games", test_repetition_and_perpetual_check_games},
        {"seed_derivation_and_openings", test_seed_derivation_and_openings},
        {"paired_matches", test_paired_matches},
        {"training_loop", test_training_loop},
        {"promotion", test_promotion},
        {"baseline_comparison", test_baseline_comparison},
        {"equal_time_comparison", test_equal_time_comparison},
        {"feature_schema_constants", test_feature_schema_constants},
        {"league_registration_and_log", test_league_registration_and_log},
    };
    for (const auto& [name, test] : tests) {
        try {
            test();
        } catch (const std::exception& error) {
            std::cerr << "FAILED " << name << ": " << error.what() << '\n';
            return 1;
        }
        std::cout << "ok " << name << '\n';
    }
    return 0;
}
