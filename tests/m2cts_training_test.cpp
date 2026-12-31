#undef NDEBUG
#include "kadoka/m2cts/m2cts.hpp"
#include "kadoka/m2cts/m2cts_training.hpp"

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::m2cts;

namespace {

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
//   責務: [make_sample: 試験用の反事実の教師を作る],
//   引数: [progress: 進行度] [quality: 専門家ごとの品質] [cost: 専門家ごとの費用],
//   戻り値: [全専門家が有効で不確実性0の教師]
// }
CounterfactualSample make_sample(double progress, std::array<double, kExpertCount> quality,
                                 std::array<double, kExpertCount> cost) {
    CounterfactualSample sample;
    sample.features.progress = progress;
    sample.valid = {true, true, true};
    sample.quality = quality;
    sample.cost = cost;
    return sample;
}

// {
//   責務: [test_js_divergence: JS divergenceの基本性質（0・上限ln2・対称・不正入力の拒否）を確かめる],
//   処理: [1: 同一分布は0 2: 排他的な分布はln2 3: 対称 4: 長さ違いと負値を拒否]
// }
void test_js_divergence() {
    const std::vector<double> p{0.5, 0.5, 0.0};
    const std::vector<double> q{0.0, 0.0, 1.0};
    const std::vector<double> r{0.2, 0.3, 0.5};
    assert(js_divergence(p, p) == 0.0);
    assert(std::abs(js_divergence(p, q) - std::log(2.0)) < 1e-12);
    assert(std::abs(js_divergence(p, r) - js_divergence(r, p)) < 1e-12);
    assert(js_divergence(p, r) > 0.0 && js_divergence(p, r) < std::log(2.0));
    expect_throws([&] { (void)js_divergence(p, std::vector<double>{1.0}); });
    expect_throws([&] { (void)js_divergence(p, std::vector<double>{-0.5, 1.0, 0.5}); });
}

// {
//   責務: [test_counterfactual_sample: 同一局面・同一予算で3専門家の反事実を作り、再現し、終局では教師にしないことを確かめる],
//   処理: [1: 全専門家が有効 2: 品質・費用・不確実性の範囲 3: 同じ入力で同じ教師 4: 欠損した専門家は無効 5: 終局は全て無効 6: 不正な設定を拒否]
// }
void test_counterfactual_sample() {
    const ExpertBundle bundle = make_default_bundle("b1");
    const Position start = Position::startpos();
    const Position history[1] = {start};
    CounterfactualOptions options;
    options.budget_playouts = 12;
    options.reference_multiplier = 2;
    const CounterfactualSample sample =
        make_counterfactual_sample(start, std::span<const Position>(history, 1), {}, bundle, options);
    for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
        assert(sample.valid[expert]);
        assert(sample.quality[expert] >= 0.0 && sample.quality[expert] <= 1.0);
        assert(sample.cost[expert] > 0.0);
        assert(sample.uncertainty[expert] >= 0.0 && sample.uncertainty[expert] <= std::log(2.0) + 1e-12);
    }
    const CounterfactualSample again =
        make_counterfactual_sample(start, std::span<const Position>(history, 1), {}, bundle, options);
    assert(again.quality == sample.quality && again.cost == sample.cost && again.uncertainty == sample.uncertainty);

    ExpertBundle partial = bundle;
    partial.experts[1] = nullptr;
    const CounterfactualSample missing =
        make_counterfactual_sample(start, std::span<const Position>(history, 1), {}, partial, options);
    assert(missing.valid[0] && !missing.valid[1] && missing.valid[2]);

    const Position mated = Position::from_sfen("4k4/4G4/4G4/9/9/9/9/9/4K4 w - 1");
    const Position mated_history[1] = {mated};
    const CounterfactualSample terminal =
        make_counterfactual_sample(mated, std::span<const Position>(mated_history, 1), {}, bundle, options);
    assert(!terminal.valid[0] && !terminal.valid[1] && !terminal.valid[2]);

    CounterfactualOptions invalid = options;
    invalid.reference_multiplier = 0;
    expect_throws(
        [&] { (void)make_counterfactual_sample(start, std::span<const Position>(history, 1), {}, bundle, invalid); });
}

// {
//   責務: [test_train_bucket_router: 反事実の教師から、局面別・費用込みで専門家の重みが学習されることを確かめる],
//   処理: [1: 序盤は長女・終盤は三女が良い教師から学習 2: 重み和1 3: 教師の無いバケットは未学習 4: 同品質なら費用の低い専門家 5: 不正設定を拒否]
// }
void test_train_bucket_router() {
    std::vector<CounterfactualSample> samples;
    for (int count = 0; count < 4; ++count) {
        samples.push_back(make_sample(0.05, {0.9, 0.4, 0.2}, {1.0, 1.0, 1.0}));
        samples.push_back(make_sample(0.9, {0.2, 0.3, 0.95}, {1.0, 1.0, 1.0}));
    }
    RouterTrainingOptions options;
    options.temperature = 0.05;
    const BucketRouterTable table = train_bucket_router(samples, options);
    RouterFeatures early;
    early.progress = 0.05;
    RouterFeatures late;
    late.progress = 0.9;
    const std::size_t early_bucket = bucket_index(early);
    const std::size_t late_bucket = bucket_index(late);
    assert(table.trained[early_bucket] && table.trained[late_bucket] && early_bucket != late_bucket);
    assert(table.weights[early_bucket][0] > 0.9 && table.weights[late_bucket][2] > 0.9);
    for (std::size_t bucket = 0; bucket < kBucketCount; ++bucket) {
        if (table.trained[bucket]) {
            assert(std::abs(table.weights[bucket][0] + table.weights[bucket][1] + table.weights[bucket][2] - 1.0) <
                   1e-9);
        }
    }
    std::size_t trained = 0;
    for (bool flag : table.trained) {
        trained += flag ? 1 : 0;
    }
    assert(trained == 2 && table.version == "bucket-router-v1");

    // 同品質なら、費用の低い専門家の重みが高い
    const std::vector<CounterfactualSample> costly{make_sample(0.05, {0.8, 0.8, 0.8}, {1.0, 5.0, 10.0})};
    RouterTrainingOptions cost_options;
    cost_options.cost_weight = 0.05;
    cost_options.temperature = 0.1;
    const BucketRouterTable cost_table = train_bucket_router(costly, cost_options);
    const auto& weights = cost_table.weights[early_bucket];
    assert(weights[0] > weights[1] && weights[1] > weights[2]);

    // min_samples に満たないバケットは学習しない
    RouterTrainingOptions strict = options;
    strict.min_samples = 5;
    const BucketRouterTable none = train_bucket_router(samples, strict);
    assert(!none.trained[early_bucket] && !none.trained[late_bucket]);

    RouterTrainingOptions invalid = options;
    invalid.temperature = 0.0;
    expect_throws([&] { (void)train_bucket_router(samples, invalid); });
    invalid = options;
    invalid.version = "";
    expect_throws([&] { (void)train_bucket_router(samples, invalid); });
}

// {
//   責務: [test_router_regret: 学習したRouterが固定Routerよりregretを下げ、regretが0以上であることを確かめる],
//   処理: [1: 教師と合うRouterはregret 0 2: 合わない単一Routerは正のregret 3: 空の教師は0]
// }
void test_router_regret() {
    std::vector<CounterfactualSample> samples;
    for (int count = 0; count < 3; ++count) {
        samples.push_back(make_sample(0.05, {0.9, 0.4, 0.2}, {1.0, 1.0, 1.0}));
        samples.push_back(make_sample(0.9, {0.2, 0.3, 0.95}, {1.0, 1.0, 1.0}));
    }
    RouterTrainingOptions options;
    options.temperature = 0.05;
    const BucketRouter learned("b1", train_bucket_router(samples, options));
    const SingleExpertRouter eldest_only(ExpertId::Eldest, "b1");
    const double learned_regret = router_regret(samples, learned, options);
    const double single_regret = router_regret(samples, eldest_only, options);
    assert(learned_regret >= 0.0 && learned_regret < 1e-9);
    assert(single_regret > learned_regret);
    assert(router_regret({}, learned, options) == 0.0);

    // 無効な専門家（欠損）は選択肢から除かれる
    CounterfactualSample masked = make_sample(0.05, {0.9, 0.4, 0.2}, {1.0, 1.0, 1.0});
    masked.valid[0] = false;
    const std::vector<CounterfactualSample> one{masked};
    assert(router_regret(one, eldest_only, options) >= 0.0);
}

// {
//   責務: [test_learned_router_in_search: 学習したRouterをM2CTSの探索へ接続し、固定位相と同じ契約で合法手を返すことを確かめる],
//   処理: [1: 反事実の教師を作って学習 2: 学習RouterでTop1探索 3: 版が表の版になる]
// }
void test_learned_router_in_search() {
    const ExpertBundle bundle = make_default_bundle("b1");
    const Position start = Position::startpos();
    const Position history[1] = {start};
    CounterfactualOptions options;
    options.budget_playouts = 8;
    options.reference_multiplier = 2;
    const std::vector<CounterfactualSample> samples{
        make_counterfactual_sample(start, std::span<const Position>(history, 1), {}, bundle, options)};
    RouterTrainingOptions training;
    training.version = "bucket-router-t1";
    const BucketRouter learned("b1", train_bucket_router(samples, training));
    SearchLimits limits;
    limits.node_limit = 30;
    const std::atomic<bool> cancel{false};
    const M2ctsOutcome outcome =
        run_m2cts(start, std::span<const Position>(history, 1), limits, {}, bundle, learned, cancel);
    assert(outcome.router_version == "bucket-router-t1" && outcome.usage.evaluated_nodes > 0);
}

// {
//   責務: [test_policy_divergence: 専門家間のpolicyの平均JS divergenceを確かめる],
//   処理: [1: 同一policyは0 2: 異なるpolicyは正 3: 欠損は無視 4: 空は0]
// }
void test_policy_divergence() {
    const auto make_output = [](ExpertId id, std::vector<double> policy) {
        ExpertOutput output;
        output.id = id;
        output.policy = std::move(policy);
        return output;
    };
    std::array<std::optional<ExpertOutput>, kExpertCount> same;
    same[0] = make_output(ExpertId::Eldest, {0.5, 0.5});
    same[1] = make_output(ExpertId::Second, {0.5, 0.5});
    std::array<std::optional<ExpertOutput>, kExpertCount> different;
    different[0] = make_output(ExpertId::Eldest, {1.0, 0.0});
    different[1] = make_output(ExpertId::Second, {0.0, 1.0});
    const std::vector<std::array<std::optional<ExpertOutput>, kExpertCount>> homogeneous{same, same};
    const std::vector<std::array<std::optional<ExpertOutput>, kExpertCount>> diverse{same, different};
    assert(mean_pairwise_policy_divergence(homogeneous) == 0.0);
    assert(std::abs(mean_pairwise_policy_divergence(diverse) - 0.5 * std::log(2.0)) < 1e-12);
    assert(mean_pairwise_policy_divergence({}) == 0.0);
}

// {
//   責務: [test_wilson_win_rate_interval: Wilson の95%信頼区間が既知の値と一致し、局数が少ないほど広がり、不正入力を拒否することを確かめる],
//   処理: [1: 50勝50敗の区間 2: 0勝10敗の区間 3: 局数が増えると区間が狭まる 4: 引き分けは0.5勝 5: 局数0と不正な合計を拒否]
// }
void test_wilson_win_rate_interval() {
    const WinRateInterval half = wilson_win_rate_interval(50, 0, 100);
    assert(std::abs(half.rate - 0.5) < 1e-12);
    assert(std::abs(half.lower - 0.4038) < 1e-3 && std::abs(half.upper - 0.5962) < 1e-3);
    const WinRateInterval none = wilson_win_rate_interval(0, 0, 10);
    assert(none.rate == 0.0 && none.lower == 0.0 && std::abs(none.upper - 0.2775) < 1e-3);
    const WinRateInterval small = wilson_win_rate_interval(5, 0, 10);
    const WinRateInterval large = wilson_win_rate_interval(500, 0, 1000);
    assert((small.upper - small.lower) > (large.upper - large.lower));
    const WinRateInterval drawn = wilson_win_rate_interval(20, 60, 100);
    assert(std::abs(drawn.rate - 0.5) < 1e-12);
    expect_throws([] { (void)wilson_win_rate_interval(0, 0, 0); });
    expect_throws([] { (void)wilson_win_rate_interval(6, 5, 10); });
}

// {
//   責務: [test_collapse_diagnosis: 集中が合理的か崩壊か、同質化かを棋力の劣化の有無で区別することを確かめる],
//   処理: [1: 均等でも偏っていても棋力が保たれれば崩壊としない 2: 集中かつ劣化なら崩壊 3: 同質化 4: 均等利用は健全 5: 利用ゼロ]
// }
void test_collapse_diagnosis() {
    ExpertUsage concentrated;
    concentrated.node_counts = {10, 5, 185};
    ExpertUsage balanced;
    balanced.node_counts = {70, 65, 65};
    const double diverse = 0.2;

    const CollapseReport benign = diagnose_usage(concentrated, 0.62, 0.60, diverse);
    assert(benign.verdict == CollapseVerdict::ConcentratedBenign && benign.max_share > 0.9);
    const CollapseReport collapsed = diagnose_usage(concentrated, 0.40, 0.60, diverse);
    assert(collapsed.verdict == CollapseVerdict::Collapsed && collapsed.strength_delta < -0.05);
    const CollapseReport healthy = diagnose_usage(balanced, 0.50, 0.60, diverse);
    assert(healthy.verdict == CollapseVerdict::Healthy && healthy.normalized_entropy > 0.99);
    const CollapseReport homogenized = diagnose_usage(balanced, 0.60, 0.60, 0.001);
    assert(homogenized.verdict == CollapseVerdict::Homogenized);
    const CollapseReport empty = diagnose_usage({}, 0.5, 0.5, diverse);
    assert(empty.verdict == CollapseVerdict::Healthy && empty.max_share == 0.0);
}

} // namespace

// {
//   責務: [test_phase_win_rates_and_calibration: 専門領域別の勝率と予測校正が既知の値と一致し、不正入力を拒否することを確かめる],
//   処理: [1: 進行度の区分と境界 2: 区分ごとの勝率と局数（空の区分を含む） 3: 引き分けの扱い 4: 完全に校正された予測の誤差0 5: 単一の過大予測の誤差 6: 不正入力を拒否]
// }
void test_phase_win_rates_and_calibration() {
    assert(classify_game_phase(0.0) == GamePhase::Opening);
    assert(classify_game_phase(0.249) == GamePhase::Opening);
    assert(classify_game_phase(0.25) == GamePhase::Middlegame);
    assert(classify_game_phase(0.59) == GamePhase::Middlegame);
    assert(classify_game_phase(0.6) == GamePhase::Endgame);
    assert(classify_game_phase(1.0) == GamePhase::Endgame);
    expect_throws([] { (void)classify_game_phase(-0.1); });
    expect_throws([] { (void)classify_game_phase(std::numeric_limits<double>::quiet_NaN()); });
    expect_throws([] { (void)classify_game_phase(0.5, 0.6, 0.25); });

    std::vector<PhaseGameResult> results;
    for (int i = 0; i < 10; ++i) {
        results.push_back({0.1, GameScore::Win});
    }
    for (int i = 0; i < 5; ++i) {
        results.push_back({0.9, GameScore::Win});
        results.push_back({0.9, GameScore::Loss});
    }
    results.push_back({0.4, GameScore::Draw});
    results.push_back({0.4, GameScore::Draw});
    const PhaseWinRates rates = phase_win_rates(results);
    assert(rates.games[0] == 10 && rates.games[1] == 2 && rates.games[2] == 10);
    assert(std::abs(rates.intervals[0].rate - 1.0) < 1e-12);
    assert(std::abs(rates.intervals[1].rate - 0.5) < 1e-12);
    assert(std::abs(rates.intervals[2].rate - 0.5) < 1e-12);
    assert(std::abs(rates.intervals[2].lower - wilson_win_rate_interval(5, 0, 10).lower) < 1e-12);
    const PhaseWinRates empty = phase_win_rates({});
    assert(empty.games[0] == 0 && empty.games[1] == 0 && empty.games[2] == 0);
    assert(empty.intervals[0].rate == 0.0 && empty.intervals[0].upper == 1.0);

    const std::vector<CalibrationSample> perfect = {{0.5, 1.0}, {0.5, 0.0}, {1.0, 1.0}};
    const CalibrationReport calibrated = calibration_report(perfect);
    assert(calibrated.bins[5].count == 2 && std::abs(calibrated.bins[5].mean_predicted - 0.5) < 1e-12);
    assert(std::abs(calibrated.bins[5].mean_outcome - 0.5) < 1e-12);
    assert(calibrated.bins[9].count == 1 && calibrated.bins[9].mean_outcome == 1.0);
    assert(std::abs(calibrated.expected_calibration_error) < 1e-12);

    const std::vector<CalibrationSample> overconfident = {{0.5, 1.0}};
    assert(std::abs(calibration_report(overconfident).expected_calibration_error - 0.5) < 1e-12);
    expect_throws([] { (void)calibration_report({}); });
    expect_throws([] { (void)calibration_report(std::vector<CalibrationSample>{{1.2, 1.0}}); });
    expect_throws([] { (void)calibration_report(std::vector<CalibrationSample>{{0.5, -0.1}}); });
}

int main() {
    test_js_divergence();
    test_counterfactual_sample();
    test_train_bucket_router();
    test_router_regret();
    test_learned_router_in_search();
    test_policy_divergence();
    test_collapse_diagnosis();
    test_wilson_win_rate_interval();
    test_phase_win_rates_and_calibration();
    return 0;
}
