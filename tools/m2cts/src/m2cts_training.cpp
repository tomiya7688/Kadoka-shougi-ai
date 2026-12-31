#include "kadoka/m2cts/m2cts_training.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace kadoka::shogi::m2cts {

namespace {

/*
{
  "責務": { "same_move": "2つの手が同じかを全フィールドで比べる" },
  "引数": { "lhs": "手1", "rhs": "手2" },
  "戻り値": { "same": "同じなら true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "visit_distribution": "根の手ごとの訪問回数を合計 1 の分布にする。訪問が無ければ一様にする" },
  "引数": { "outcome": "探索結果" },
  "戻り値": { "distribution": "合法手と同じ並びの分布" }
}
*/
std::vector<double> visit_distribution(const M2ctsOutcome& outcome) {
    std::vector<double> distribution;
    double total = 0.0;
    for (const RootMoveStats& stats : outcome.root_moves) {
        distribution.push_back(static_cast<double>(stats.visits));
        total += static_cast<double>(stats.visits);
    }
    for (double& value : distribution) {
        value = total > 0.0 ? value / total : 1.0 / static_cast<double>(distribution.size());
    }
    return distribution;
}

/*
{
  "責務": { "kl_term": "KL(p||m) の1要素を返す。p が 0 の項は 0" },
  "引数": { "p": "分布の要素", "m": "平均分布の要素" },
  "戻り値": { "term": "p * ln(p/m)" }
}
*/
double kl_term(double p, double m) {
    return p > 0.0 ? p * std::log(p / m) : 0.0;
}

} // namespace

/*
{
  "責務": { "js_divergence": "2つの確率分布の Jensen-Shannon divergence を返す" },
  "引数": { "p": "分布1", "q": "分布2" },
  "戻り値": { "divergence": "0 以上 ln2 以下" },
  "エラー": { "std::invalid_argument": "長さが違う、または非有限・負の要素がある" }
}
*/
double js_divergence(std::span<const double> p, std::span<const double> q) {
    if (p.size() != q.size()) {
        throw std::invalid_argument("m2cts js_divergence needs distributions of the same length");
    }
    double total = 0.0;
    for (std::size_t index = 0; index < p.size(); ++index) {
        if (!std::isfinite(p[index]) || !std::isfinite(q[index]) || p[index] < 0.0 || q[index] < 0.0) {
            throw std::invalid_argument("m2cts js_divergence needs finite non-negative probabilities");
        }
        const double mean = 0.5 * (p[index] + q[index]);
        if (mean > 0.0) {
            total += 0.5 * kl_term(p[index], mean) + 0.5 * kl_term(q[index], mean);
        }
    }
    return std::max(0.0, total);
}

/*
{
  "責務": { "make_counterfactual_sample": "同一局面・同一予算で各専門家を単独探索し、基準探索との差から router 教師を1件作る" },
  "引数": { "position": "根局面", "history": "履歴", "config": "探索設定", "bundle": "専門家の組", "options": "予算設定" },
  "戻り値": { "sample": "反事実の教師1件" },
  "エラー": { "std::invalid_argument": "reference_multiplier が 0、または value_weight が [0,1] の外" }
}
*/
CounterfactualSample make_counterfactual_sample(const Position& position, std::span<const Position> history,
                                                const M2ctsConfig& config, const ExpertBundle& bundle,
                                                const CounterfactualOptions& options) {
    if (options.reference_multiplier == 0 || !(options.value_weight >= 0.0 && options.value_weight <= 1.0)) {
        throw std::invalid_argument("m2cts counterfactual options are invalid");
    }
    const std::atomic<bool> cancel{false};
    CounterfactualSample sample;
    sample.features = extract_router_features(position, 0, 0.0, config.progress_plies);

    // 基準探索は全専門家を混合し、倍率つきの予算で行う
    M2ctsConfig reference_config = config;
    reference_config.mode = SelectionMode::AllExperts;
    SearchLimits reference_limits;
    reference_limits.node_limit = options.budget_playouts * options.reference_multiplier;
    const UniformRouter uniform(bundle.version);
    const M2ctsOutcome reference =
        run_m2cts(position, history, reference_limits, reference_config, bundle, uniform, cancel);
    if (reference.root_moves.empty()) {
        // 終局などで根の手が無い局面は、教師に使えない
        return sample;
    }

    // 専門家ごとに同じ予算の単独探索を行い、各根 policy を集める
    std::array<std::vector<double>, kExpertCount> distributions;
    std::array<M2ctsOutcome, kExpertCount> outcomes;
    M2ctsConfig single_config = config;
    single_config.mode = SelectionMode::Top1;
    SearchLimits single_limits;
    single_limits.node_limit = options.budget_playouts;
    for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
        if (!bundle.experts[expert]) {
            continue;
        }
        const SingleExpertRouter router(static_cast<ExpertId>(expert), bundle.version);
        outcomes[expert] = run_m2cts(position, history, single_limits, single_config, bundle, router, cancel);
        distributions[expert] = visit_distribution(outcomes[expert]);
        sample.valid[expert] = !distributions[expert].empty();
    }
    // 有効な専門家の平均分布を、不確実性の基準にする
    std::vector<double> mean(reference.root_moves.size(), 0.0);
    std::size_t valid_count = 0;
    for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
        if (!sample.valid[expert]) {
            continue;
        }
        ++valid_count;
        for (std::size_t move = 0; move < mean.size(); ++move) {
            mean[move] += distributions[expert][move];
        }
    }
    for (double& value : mean) {
        value = valid_count > 0 ? value / static_cast<double>(valid_count) : 0.0;
    }
    for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
        if (!sample.valid[expert]) {
            continue;
        }
        const double value_agreement =
            1.0 - std::min(1.0, std::abs(outcomes[expert].root_value - reference.root_value) / 2.0);
        const double move_match = same_move(outcomes[expert].result.best_move, reference.result.best_move) ? 1.0 : 0.0;
        sample.quality[expert] = options.value_weight * value_agreement + (1.0 - options.value_weight) * move_match;
        sample.cost[expert] = outcomes[expert].usage.cost[expert];
        sample.uncertainty[expert] = js_divergence(distributions[expert], mean);
    }
    return sample;
}

/*
{
  "責務": { "sample_utility": "教師1件の専門家の効用（品質 - 費用 - 不確実性）を返す" },
  "引数": { "sample": "教師", "expert": "専門家の添字", "options": "重み設定" },
  "戻り値": { "utility": "効用。無効な専門家は負の無限大" }
}
*/
double sample_utility(const CounterfactualSample& sample, std::size_t expert, const RouterTrainingOptions& options) {
    if (!sample.valid[expert]) {
        return -std::numeric_limits<double>::infinity();
    }
    return sample.quality[expert] - options.cost_weight * sample.cost[expert] -
           options.uncertainty_weight * sample.uncertainty[expert];
}

/*
{
  "責務": { "train_bucket_router": "反事実の教師からバケットごとの専門家の重みを学習する" },
  "引数": { "samples": "教師", "options": "学習設定" },
  "戻り値": { "table": "バケット表" },
  "エラー": { "std::invalid_argument": "温度が正でない、重みが負、またはバージョンが空" }
}
*/
BucketRouterTable train_bucket_router(std::span<const CounterfactualSample> samples,
                                      const RouterTrainingOptions& options) {
    if (!(options.temperature > 0.0) || !std::isfinite(options.temperature) || options.cost_weight < 0.0 ||
        options.uncertainty_weight < 0.0 || options.version.empty()) {
        throw std::invalid_argument("m2cts router training options are invalid");
    }
    std::array<std::array<double, kExpertCount>, kBucketCount> sums{};
    std::array<std::size_t, kBucketCount> counts{};
    for (const CounterfactualSample& sample : samples) {
        std::array<double, kExpertCount> utility{};
        double top = -std::numeric_limits<double>::infinity();
        for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
            utility[expert] = sample_utility(sample, expert, options);
            top = std::max(top, utility[expert]);
        }
        // 有効な専門家が1体も無い教師は使わない
        if (!std::isfinite(top)) {
            continue;
        }
        std::array<double, kExpertCount> weights{};
        double total = 0.0;
        for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
            weights[expert] =
                std::isfinite(utility[expert]) ? std::exp((utility[expert] - top) / options.temperature) : 0.0;
            total += weights[expert];
        }
        const std::size_t bucket = bucket_index(sample.features);
        for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
            sums[bucket][expert] += weights[expert] / total;
        }
        counts[bucket] += 1;
    }
    BucketRouterTable table;
    table.version = options.version;
    for (std::size_t bucket = 0; bucket < kBucketCount; ++bucket) {
        if (counts[bucket] == 0 || counts[bucket] < options.min_samples) {
            continue;
        }
        table.trained[bucket] = true;
        for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
            table.weights[bucket][expert] = sums[bucket][expert] / static_cast<double>(counts[bucket]);
        }
    }
    return table;
}

/*
{
  "責務": { "router_regret": "Router が選んだ専門家と、有効な専門家の最良との効用差の平均を返す" },
  "引数": { "samples": "教師", "router": "評価する Router", "options": "効用の重み" },
  "戻り値": { "regret": "平均 regret。教師が空なら 0" }
}
*/
double router_regret(std::span<const CounterfactualSample> samples, const Router& router,
                     const RouterTrainingOptions& options) {
    double total = 0.0;
    std::size_t used = 0;
    for (const CounterfactualSample& sample : samples) {
        const std::optional<std::array<double, kExpertCount>> weights =
            finalize_weights(router.route(sample.features).weights, sample.valid);
        if (!weights) {
            continue;
        }
        std::size_t chosen = 0;
        bool found = false;
        double best = -std::numeric_limits<double>::infinity();
        for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
            if (!sample.valid[expert]) {
                continue;
            }
            best = std::max(best, sample_utility(sample, expert, options));
            if (!found || (*weights)[expert] > (*weights)[chosen]) {
                chosen = expert;
                found = true;
            }
        }
        total += best - sample_utility(sample, chosen, options);
        ++used;
    }
    return used > 0 ? total / static_cast<double>(used) : 0.0;
}

/*
{
  "責務": { "mean_pairwise_policy_divergence": "局面群での専門家3体の policy の平均 JS divergence を返す" },
  "引数": { "outputs": "局面ごとの3体の出力" },
  "戻り値": { "divergence": "平均。対象が無ければ 0" }
}
*/
double mean_pairwise_policy_divergence(std::span<const std::array<std::optional<ExpertOutput>, kExpertCount>> outputs) {
    double total = 0.0;
    std::size_t pairs = 0;
    for (const auto& position_outputs : outputs) {
        for (std::size_t first = 0; first < kExpertCount; ++first) {
            for (std::size_t second = first + 1; second < kExpertCount; ++second) {
                if (!position_outputs[first] || !position_outputs[second]) {
                    continue;
                }
                total += js_divergence(position_outputs[first]->policy, position_outputs[second]->policy);
                ++pairs;
            }
        }
    }
    return pairs > 0 ? total / static_cast<double>(pairs) : 0.0;
}

/*
{
  "責務": { "diagnose_usage": "利用分布と棋力差から、合理的な集中・崩壊・同質化を区別する" },
  "引数": { "usage": "利用集計", "router_win_rate": "Router の勝率", "baseline_win_rate": "基準の勝率", "mean_policy_divergence": "専門家間の平均 JS divergence", "options": "閾値" },
  "戻り値": { "report": "診断結果" }
}
*/
CollapseReport diagnose_usage(const ExpertUsage& usage, double router_win_rate, double baseline_win_rate,
                              double mean_policy_divergence, const CollapseOptions& options) {
    CollapseReport report;
    report.strength_delta = router_win_rate - baseline_win_rate;
    report.mean_policy_divergence = mean_policy_divergence;
    double total = 0.0;
    for (std::uint64_t count : usage.node_counts) {
        total += static_cast<double>(count);
    }
    double entropy = 0.0;
    for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
        report.shares[expert] = total > 0.0 ? static_cast<double>(usage.node_counts[expert]) / total : 0.0;
        report.max_share = std::max(report.max_share, report.shares[expert]);
        if (report.shares[expert] > 0.0) {
            entropy -= report.shares[expert] * std::log(report.shares[expert]);
        }
    }
    report.normalized_entropy = entropy / std::log(static_cast<double>(kExpertCount));
    if (mean_policy_divergence < options.homogeneity_threshold) {
        report.verdict = CollapseVerdict::Homogenized;
        return report;
    }
    const bool concentrated = report.max_share >= options.max_share_threshold;
    if (concentrated && report.strength_delta <= -options.strength_margin) {
        report.verdict = CollapseVerdict::Collapsed;
    } else if (concentrated) {
        report.verdict = CollapseVerdict::ConcentratedBenign;
    } else {
        report.verdict = CollapseVerdict::Healthy;
    }
    return report;
}

WinRateInterval wilson_win_rate_interval(std::uint64_t wins, std::uint64_t draws, std::uint64_t games) {
    if (games == 0 || wins + draws > games) {
        throw std::invalid_argument("wilson_win_rate_interval: 局数が 0、または勝ち・引き分けが局数を超えています");
    }
    // 両側 95% の標準正規分布の分位点（#435 の統計比較の固定値）
    constexpr double z = 1.959963984540054;
    const double n = static_cast<double>(games);
    const double p = (static_cast<double>(wins) + 0.5 * static_cast<double>(draws)) / n;
    const double z2 = z * z;
    const double denominator = 1.0 + z2 / n;
    const double center = (p + z2 / (2.0 * n)) / denominator;
    const double half = z * std::sqrt(p * (1.0 - p) / n + z2 / (4.0 * n * n)) / denominator;
    WinRateInterval interval;
    interval.rate = p;
    interval.lower = std::clamp(center - half, 0.0, 1.0);
    interval.upper = std::clamp(center + half, 0.0, 1.0);
    return interval;
}

GamePhase classify_game_phase(double progress, double first_boundary, double second_boundary) {
    if (!std::isfinite(progress) || progress < 0.0 || progress > 1.0) {
        throw std::invalid_argument("classify_game_phase: 進行度は [0,1] の有限な値にしてください");
    }
    if (!(first_boundary > 0.0) || !(first_boundary < second_boundary) || !(second_boundary <= 1.0)) {
        throw std::invalid_argument("classify_game_phase: 境界は 0 < 第1境界 < 第2境界 <= 1 にしてください");
    }
    if (progress < first_boundary) {
        return GamePhase::Opening;
    }
    if (progress < second_boundary) {
        return GamePhase::Middlegame;
    }
    return GamePhase::Endgame;
}

PhaseWinRates phase_win_rates(std::span<const PhaseGameResult> results, double first_boundary, double second_boundary) {
    std::array<std::uint64_t, kGamePhaseCount> wins{};
    std::array<std::uint64_t, kGamePhaseCount> draws{};
    std::array<std::uint64_t, kGamePhaseCount> games{};
    for (const PhaseGameResult& result : results) {
        const auto index =
            static_cast<std::size_t>(classify_game_phase(result.progress, first_boundary, second_boundary));
        ++games[index];
        if (result.score == GameScore::Win) {
            ++wins[index];
        } else if (result.score == GameScore::Draw) {
            ++draws[index];
        }
    }
    PhaseWinRates rates;
    rates.games = games;
    for (std::size_t index = 0; index < kGamePhaseCount; ++index) {
        if (games[index] > 0) {
            rates.intervals[index] = wilson_win_rate_interval(wins[index], draws[index], games[index]);
        }
    }
    return rates;
}

CalibrationReport calibration_report(std::span<const CalibrationSample> samples) {
    if (samples.empty()) {
        throw std::invalid_argument("calibration_report: 試料が空です");
    }
    CalibrationReport report;
    std::array<double, kCalibrationBinCount> sum_predicted{};
    std::array<double, kCalibrationBinCount> sum_outcome{};
    for (const CalibrationSample& sample : samples) {
        if (!std::isfinite(sample.predicted) || sample.predicted < 0.0 || sample.predicted > 1.0 ||
            !std::isfinite(sample.outcome) || sample.outcome < 0.0 || sample.outcome > 1.0) {
            throw std::invalid_argument("calibration_report: 予測と結果は [0,1] の有限な値にしてください");
        }
        const auto raw_index = static_cast<std::size_t>(std::floor(sample.predicted * kCalibrationBinCount));
        const std::size_t index = std::min(raw_index, kCalibrationBinCount - 1);
        ++report.bins[index].count;
        sum_predicted[index] += sample.predicted;
        sum_outcome[index] += sample.outcome;
    }
    const double total = static_cast<double>(samples.size());
    double error = 0.0;
    for (std::size_t index = 0; index < kCalibrationBinCount; ++index) {
        CalibrationBin& bin = report.bins[index];
        if (bin.count == 0) {
            continue;
        }
        const double count = static_cast<double>(bin.count);
        bin.mean_predicted = sum_predicted[index] / count;
        bin.mean_outcome = sum_outcome[index] / count;
        error += (count / total) * std::abs(bin.mean_predicted - bin.mean_outcome);
    }
    report.expected_calibration_error = error;
    return report;
}

} // namespace kadoka::shogi::m2cts
