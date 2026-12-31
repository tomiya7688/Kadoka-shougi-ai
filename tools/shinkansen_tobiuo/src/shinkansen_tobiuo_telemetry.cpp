#include "kadoka/tobiuo/shinkansen_tobiuo_telemetry.hpp"

#include <algorithm>
#include <chrono>
#include <set>

namespace kadoka::tobiuo {

namespace {

// {
//   責務: [make_sample: 探索の結果と経過時間から消費の記録を作る],
//   引数: [result: 探索結果] [start: 開始時刻] [limits: 制限],
//   戻り値: [sample: 消費の記録],
//   処理: [1: 経過時間を求める] [2: 時間制限を超えたかを調べる]
// }
ThinkSample make_sample(const shogi::SearchResult& result, std::chrono::steady_clock::time_point start,
                        const shogi::SearchLimits& limits) {
    const auto elapsed = std::chrono::steady_clock::now() - start;
    ThinkSample sample;
    sample.nodes = result.nodes;
    sample.micros = std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
    sample.depth = result.depth;
    sample.timed_out = limits.time_limit && elapsed > *limits.time_limit;
    return sample;
}

} // namespace

// {
//   責務: [RecordingEngine: 包む Engine を受け取る],
//   引数: [inner: 包む Engine],
//   副作用: [なし],
//   エラー: [なし]
// }
RecordingEngine::RecordingEngine(shogi::Engine& inner) : inner_(inner) {}

// {
//   責務: [name: 包んだ Engine の名前を返す],
//   戻り値: [name: 名前]
// }
std::string RecordingEngine::name() const {
    return inner_.name();
}

// {
//   責務: [search: 包んだ Engine で探索して消費を記録する],
//   引数: [position: 局面] [limits: 制限],
//   戻り値: [result: 包んだ Engine の結果],
//   副作用: [samples_ へ追加する]
// }
shogi::SearchResult RecordingEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const auto start = std::chrono::steady_clock::now();
    const shogi::SearchResult result = inner_.search(position, limits);
    samples_.push_back(make_sample(result, start, limits));
    return result;
}

// {
//   責務: [history_aware: 包んだ Engine の値を返す],
//   戻り値: [aware: 履歴を使うか]
// }
bool RecordingEngine::history_aware() const {
    return inner_.history_aware();
}

// {
//   責務: [search: 履歴つきの要求を渡して消費を記録する],
//   引数: [request: 要求],
//   戻り値: [result: 包んだ Engine の結果],
//   副作用: [samples_ へ追加する]
// }
shogi::SearchResult RecordingEngine::search(const shogi::SearchRequest& request) {
    const auto start = std::chrono::steady_clock::now();
    const shogi::SearchResult result = inner_.search(request);
    samples_.push_back(make_sample(result, start, request.limits));
    return result;
}

// {
//   責務: [respond_to_mutual_impasse_offer: 包んだ Engine の応答を返す],
//   引数: [position: 局面],
//   戻り値: [response: 応答]
// }
shogi::MutualImpasseResponse RecordingEngine::respond_to_mutual_impasse_offer(const shogi::Position& position) {
    return inner_.respond_to_mutual_impasse_offer(position);
}

// {
//   責務: [samples: 消費の記録を返す],
//   戻り値: [samples: 記録]
// }
const std::vector<ThinkSample>& RecordingEngine::samples() const {
    return samples_;
}

// {
//   責務: [summarize_self_compute: 消費と判断の記録を集計する],
//   引数: [think: 消費] [trace: 判断],
//   戻り値: [metrics: 集計],
//   処理: [1: 合計と平均を求める] [2: 95 パーセント点を最近順位法で求める] [3: 判断の記録を集計する]
// }
SelfComputeMetrics summarize_self_compute(const std::vector<ThinkSample>& think, const std::vector<MoveTrace>& trace) {
    SelfComputeMetrics metrics;
    metrics.moves = think.size();
    std::vector<std::int64_t> times;
    for (const ThinkSample& sample : think) {
        metrics.total_micros += sample.micros;
        metrics.average_nodes += static_cast<double>(sample.nodes);
        metrics.average_depth += static_cast<double>(sample.depth);
        metrics.timeouts += sample.timed_out ? 1U : 0U;
        times.push_back(sample.micros);
    }
    if (!think.empty()) {
        const auto count = static_cast<double>(think.size());
        metrics.average_micros = static_cast<double>(metrics.total_micros) / count;
        metrics.average_nodes /= count;
        metrics.average_depth /= count;
        std::sort(times.begin(), times.end());
        metrics.p95_micros = times[(times.size() * 95 + 99) / 100 - 1];
    }
    std::size_t hits = 0;
    for (const MoveTrace& move : trace) {
        hits += move.prepared_hit ? 1U : 0U;
        metrics.critical_nodes += move.critical ? move.nodes : 0U;
    }
    if (!trace.empty()) {
        metrics.fast_exit_rate = static_cast<double>(hits) / static_cast<double>(trace.size());
        metrics.bank_remaining = trace.back().bank_balance;
    }
    return metrics;
}

// {
//   責務: [strength_per_cpu_second: 秒あたりの得点を返す],
//   引数: [score: 得点] [metrics: 集計],
//   戻り値: [value: 秒あたりの得点]
// }
double strength_per_cpu_second(double score, const SelfComputeMetrics& metrics) {
    if (metrics.total_micros <= 0) {
        return 0.0;
    }
    return score * 1000000.0 / static_cast<double>(metrics.total_micros);
}

// {
//   責務: [classify_tobiuo_failures: 記録と勝敗から失敗類型を付ける],
//   処理: [1: 手ごとの条件を調べる] [2: 対局全体の条件を調べる] [3: 重複を除いて列挙の順で返す],
//   引数: [trace: 記録] [outcome: 勝敗] [config: 設定] [thresholds: 閾値] [reference_width: 基準の候補幅],
//   戻り値: [failures: 該当した類型],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<TobiuoFailure> classify_tobiuo_failures(const std::vector<MoveTrace>& trace, SelfOutcome outcome,
                                                    const TobiuoConfig& config, const FailureThresholds& thresholds,
                                                    std::optional<double> reference_width) {
    std::set<TobiuoFailure> found;
    const bool lost = outcome == SelfOutcome::Loss;
    const auto wide = static_cast<double>(config.shock_width_threshold);
    double used = 0.0;
    double budget = 0.0;
    double width_sum = 0.0;
    std::size_t searched = 0;
    std::size_t shocks = 0;
    std::optional<int> last_value{};
    bool simple_before = false;
    bool narrow_before = false;
    bool cache_before = false;
    for (const MoveTrace& move : trace) {
        used += static_cast<double>(move.nodes);
        budget += static_cast<double>(move.normal_budget);
        shocks += move.shock ? 1U : 0U;
        if (move.critical && move.bank_available > 0 && move.bank_withdrawn == 0) {
            found.insert(TobiuoFailure::BankUnused);
        }
        if (move.bank_withdrawn > 0 && move.gap >= config.fast_gap_cp) {
            found.insert(TobiuoFailure::BadInvestment);
        }
        if (cache_before && move.shock && lost) {
            found.insert(TobiuoFailure::CacheTrap);
        }
        cache_before = move.prepared_hit;
        if (move.prepared_hit) {
            simple_before = true;
            continue;
        }
        if (!move.searched) {
            continue;
        }
        ++searched;
        width_sum += move.expected_width;
        if (simple_before && last_value && move.value < *last_value - config.shock_cp) {
            found.insert(TobiuoFailure::FalseSimple);
        }
        if (narrow_before && move.expected_width >= wide) {
            found.insert(TobiuoFailure::FutureComplexityBomb);
        }
        if (lost && move.best_value - move.value >= config.strength_tolerance_cp / 2 && move.best_value > move.value) {
            found.insert(TobiuoFailure::OverSimplification);
        }
        if (outcome == SelfOutcome::Draw && move.value >= thresholds.winning_cp) {
            found.insert(TobiuoFailure::DrawSimplification);
        }
        simple_before = !move.critical && move.gap >= config.fast_gap_cp;
        narrow_before = move.expected_width < wide;
        last_value = move.value;
    }
    if (lost && budget > 0.0 && used < thresholds.fast_loss_ratio * budget) {
        found.insert(TobiuoFailure::FastLoss);
    }
    if (lost && !trace.empty() && trace.back().bank_balance > trace.back().normal_budget) {
        found.insert(TobiuoFailure::ClockHoarding);
    }
    if (outcome != SelfOutcome::Win && shocks >= thresholds.maze_shocks) {
        found.insert(TobiuoFailure::MazeCaptured);
    }
    if (reference_width && searched > 0 && width_sum / static_cast<double>(searched) < wide &&
        *reference_width >= wide) {
        found.insert(TobiuoFailure::EngineSpecificOverfit);
    }
    return {found.begin(), found.end()};
}

} // namespace kadoka::tobiuo
