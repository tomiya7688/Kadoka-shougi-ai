#include "kadoka/hybrid/adaptive_stop.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace kadoka::hybrid {
namespace {

/*
{
  "責務": {"validate_convergence": "収束の閾値を検査する"},
  "処理": ["収束の閾値を検査する"],
  "引数": {"config": "閾値"},
  "戻り値": [],
  "エラー": {"std::invalid_argument": "範囲外"}
}
*/
void validate_convergence(const ConvergenceConfig& config) {
    if (!std::isfinite(config.min_confidence) || config.min_confidence < 0.0 || config.min_confidence > 1.0)
        throw std::invalid_argument("min_confidence must be within [0, 1]");
    if (config.max_score_delta_cp < 0)
        throw std::invalid_argument("max_score_delta_cp must be non-negative");
    if (config.stable_iterations == 0)
        throw std::invalid_argument("stable_iterations must be 1 or more");
}

/*
{
  "責務": {"same_move": "2つの指し手が同じかを判定する"},
  "処理": ["2つの指し手が同じかを判定する"],
  "引数": {"a": "手", "b": "手"},
  "戻り値": {"same": "同じならtrue"}
}
*/
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/*
{
  "責務": {"mode_name": "停止モードの表示名を返す"},
  "処理": ["停止モードの表示名を返す"],
  "引数": {"mode": "停止モード"},
  "戻り値": {"name": "time / con / inf"}
}
*/
const char* mode_name(const SearchStopMode mode) {
    switch (mode) {
    case SearchStopMode::Time:
        return "time";
    case SearchStopMode::Convergence:
        return "con";
    case SearchStopMode::Full:
        return "inf";
    }
    return "unknown";
}

/*
{
  "責務": {"reason_name": "停止理由の表示名を返す"},
  "処理": ["停止理由の表示名を返す"],
  "引数": {"reason": "停止理由（空可）"},
  "戻り値": {"name": "表示名。空なら none"}
}
*/
const char* reason_name(const std::optional<StopReason>& reason) {
    if (!reason)
        return "none";
    switch (*reason) {
    case StopReason::TreeExhausted:
        return "tree_exhausted";
    case StopReason::Converged:
        return "converged";
    case StopReason::TimeLimit:
        return "time_limit";
    case StopReason::NodeLimit:
        return "node_limit";
    case StopReason::DepthLimit:
        return "depth_limit";
    case StopReason::Cancelled:
        return "cancelled";
    }
    return "unknown";
}

/*
{
  "責務": {"append": "任意の値を key=value で追記する"},
  "処理": ["任意の値を key=value で追記する"],
  "引数": {"out": "出力先", "key": "名前", "value": "値（空なら none）"},
  "戻り値": []
}
*/
template <typename T> void append(std::ostream& out, const char* key, const std::optional<T>& value) {
    out << ' ' << key << '=';
    if (value)
        out << *value;
    else
        out << "none";
}

} // namespace

void validate(const AdaptiveSearchPolicy& policy) {
    if (policy.mode != SearchStopMode::Time && policy.mode != SearchStopMode::Convergence &&
        policy.mode != SearchStopMode::Full)
        throw std::invalid_argument("unknown search stop mode");
    if (policy.mode == SearchStopMode::Time) {
        if (!policy.time_limit || policy.time_limit->count() <= 0)
            throw std::invalid_argument("time mode requires a positive time_limit");
    } else if (policy.time_limit) {
        throw std::invalid_argument("time_limit is only valid in time mode");
    }
    if (policy.time_safety_margin.count() < 0)
        throw std::invalid_argument("time_safety_margin must be non-negative");
    validate_convergence(policy.convergence);
}

shogi::SearchLimits resolve_limits(const AdaptiveSearchPolicy& policy, const shogi::SearchLimits& external) {
    validate(policy);
    if ((external.node_limit && *external.node_limit == 0) || (external.depth_limit && *external.depth_limit == 0))
        throw std::invalid_argument("node_limit and depth_limit must be 1 or more");
    if (policy.mode == SearchStopMode::Full) {
        if (external.time_limit || external.node_limit || external.depth_limit)
            throw std::invalid_argument("full search does not accept time, node, or depth limits");
        return {};
    }
    if (policy.mode == SearchStopMode::Convergence) {
        if (external.time_limit)
            throw std::invalid_argument("convergence search does not accept a time limit");
        return external;
    }
    shogi::SearchLimits limits = external;
    // MatchClockは持ち時間切れの直前に0を返し得るため、0は即時停止の指示として扱う。
    if (limits.time_limit && limits.time_limit->count() < 0)
        throw std::invalid_argument("time_limit must be non-negative");
    limits.time_limit = limits.time_limit ? std::min(*limits.time_limit, *policy.time_limit) : *policy.time_limit;
    return limits;
}

confidence::ConfidenceInputs make_confidence_inputs(const IterationObservation& observation) {
    confidence::ConfidenceInputs inputs{};
    inputs.search_depth = observation.depth;
    inputs.search_nodes = observation.nodes;
    if (observation.second_score_cp) {
        const auto gap = static_cast<double>(observation.score_cp) - *observation.second_score_cp;
        inputs.candidate_gap_cp = std::max(0.0, gap);
    }
    if (observation.evaluation) {
        inputs.engine_disagreement = observation.evaluation->disagreement;
        inputs.policy_entropy = observation.evaluation->policy_entropy;
    }
    return inputs;
}

ConvergenceDetector::ConvergenceDetector(const ConvergenceConfig& config) : config_(config) {
    validate_convergence(config_);
}

bool ConvergenceDetector::observe(const IterationObservation& observation, const double confidence) {
    if (observation.depth <= previous_depth_)
        throw std::invalid_argument("iteration depth must increase");
    if (!std::isfinite(confidence) || confidence < 0.0 || confidence > 1.0)
        throw std::invalid_argument("confidence must be within [0, 1]");
    const auto delta = std::llabs(static_cast<long long>(observation.score_cp) - previous_score_);
    const bool stable = previous_move_ && same_move(*previous_move_, observation.best_move) &&
                        delta <= config_.max_score_delta_cp && confidence >= config_.min_confidence;
    stable_count_ = stable ? stable_count_ + 1 : 0;
    previous_move_ = observation.best_move;
    previous_score_ = observation.score_cp;
    previous_depth_ = observation.depth;
    return stable_count_ >= config_.stable_iterations;
}

unsigned ConvergenceDetector::stable_count() const noexcept {
    return stable_count_;
}

AdaptiveStopController::AdaptiveStopController(const AdaptiveSearchPolicy& policy,
                                               const confidence::ConfidenceScorer& scorer,
                                               const shogi::SearchLimits& external)
    : policy_(policy), limits_(resolve_limits(policy, external)), scorer_(scorer), detector_(policy.convergence) {
    diagnostics_.mode = policy_.mode;
}

bool AdaptiveStopController::time_expired(const std::chrono::milliseconds elapsed) const noexcept {
    if (!limits_.time_limit)
        return false;
    // 上限が余裕より短い場合も、半分の時間は探索に使う。
    const auto budget = std::max(*limits_.time_limit - policy_.time_safety_margin, *limits_.time_limit / 2);
    return elapsed >= budget;
}

std::optional<StopReason> AdaptiveStopController::poll(const std::chrono::milliseconds elapsed,
                                                       const std::uint64_t nodes) {
    if (diagnostics_.stop_reason)
        return diagnostics_.stop_reason;
    if (limits_.node_limit && nodes >= *limits_.node_limit)
        diagnostics_.stop_reason = StopReason::NodeLimit;
    else if (time_expired(elapsed))
        diagnostics_.stop_reason = StopReason::TimeLimit;
    if (diagnostics_.stop_reason) {
        diagnostics_.nodes = nodes;
        diagnostics_.elapsed = elapsed;
    }
    return diagnostics_.stop_reason;
}

std::optional<StopReason> AdaptiveStopController::on_iteration(const IterationObservation& observation) {
    const double confidence = scorer_.score(make_confidence_inputs(observation)).confidence;
    const bool converged = detector_.observe(observation, confidence);

    diagnostics_.completed_depth = observation.depth;
    diagnostics_.nodes = observation.nodes;
    diagnostics_.elapsed = observation.elapsed;
    diagnostics_.final_confidence = confidence;
    diagnostics_.stable_count = detector_.stable_count();
    diagnostics_.evaluation = observation.evaluation.value_or(HybridScore{});

    if (diagnostics_.stop_reason)
        return diagnostics_.stop_reason;
    if (observation.tree_exhausted)
        diagnostics_.stop_reason = StopReason::TreeExhausted;
    else if (converged && policy_.mode != SearchStopMode::Full)
        diagnostics_.stop_reason = StopReason::Converged;
    else if (limits_.depth_limit && observation.depth >= *limits_.depth_limit)
        diagnostics_.stop_reason = StopReason::DepthLimit;
    else if (limits_.node_limit && observation.nodes >= *limits_.node_limit)
        diagnostics_.stop_reason = StopReason::NodeLimit;
    else if (time_expired(observation.elapsed))
        diagnostics_.stop_reason = StopReason::TimeLimit;
    return diagnostics_.stop_reason;
}

void AdaptiveStopController::cancel() noexcept {
    if (!diagnostics_.stop_reason)
        diagnostics_.stop_reason = StopReason::Cancelled;
}

const shogi::SearchLimits& AdaptiveStopController::limits() const noexcept {
    return limits_;
}

const SearchDiagnostics& AdaptiveStopController::diagnostics() const noexcept {
    return diagnostics_;
}

std::string to_info_string(const SearchDiagnostics& diagnostics) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "stop_mode=" << mode_name(diagnostics.mode) << " stop_reason=" << reason_name(diagnostics.stop_reason)
        << " depth=" << diagnostics.completed_depth << " nodes=" << diagnostics.nodes
        << " elapsed_ms=" << diagnostics.elapsed.count() << " stable_count=" << diagnostics.stable_count;
    append(out, "confidence", diagnostics.final_confidence);
    append(out, "handcrafted_cp", diagnostics.evaluation.handcrafted_cp);
    append(out, "learned_cp", diagnostics.evaluation.learned_cp);
    append(out, "fused_cp", diagnostics.evaluation.fused_cp);
    append(out, "disagreement", diagnostics.evaluation.disagreement);
    out << " learned_used=" << diagnostics.evaluation.learned_used
        << " learned_rejected=" << diagnostics.evaluation.learned_rejected;
    return out.str();
}

} // namespace kadoka::hybrid
