#include "kadoka/search_time/time_manager.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

namespace kadoka::search_time {
namespace {

// 評価項目の版。評価の式を変えたら上げる。
constexpr const char* kModelId = "handcrafted_evaluator";
constexpr const char* kModelVersion = "v1";

/* {"責務": "時間管理の使い方を固定の名前にする", "引数": "[mode: 使い方]", "戻り値": "名前"} */
const char* mode_name(const TimeMode mode) {
    switch (mode) {
    case TimeMode::FixedPerMove:
        return "fixed";
    case TimeMode::ComplexityOnly:
        return "complexity";
    case TimeMode::ConfidenceAware:
        return "confidence";
    }
    return "unknown";
}

/* {"責務": "打ち切り以外の終了理由を telemetry の名前にする", "引数": "[reason: 探索の終了理由]", "戻り値": "名前"} */
const char* reason_name(const alpha_beta::StopReason reason) {
    switch (reason) {
    case alpha_beta::StopReason::DepthLimit:
        return "depth_limit";
    case alpha_beta::StopReason::NodeLimit:
        return "node_limit";
    case alpha_beta::StopReason::HardDeadline:
        return "hard_deadline";
    case alpha_beta::StopReason::ExternalStop:
        return "external_stop";
    case alpha_beta::StopReason::NoLegalMoves:
        return "no_legal_moves";
    case alpha_beta::StopReason::Observer:
        return "observer";
    }
    return "unknown";
}

} // namespace

double position_complexity(const shogi::Position& position) {
    const auto moves = shogi::generate_legal_moves(position);
    const auto captures = std::count_if(moves.begin(), moves.end(),
                                        [&](const shogi::Move& move) { return !position.at(move.to).empty(); });
    double value = 0.5 + std::min<double>(static_cast<double>(moves.size()), 120.0) / 120.0 * 0.6 +
                   std::min<double>(static_cast<double>(captures), 8.0) / 8.0 * 0.3;
    if (shogi::is_in_check(position, position.side_to_move()))
        value += 0.1;
    return std::min(value, 1.5);
}

TimeBudget make_budget(const std::int64_t time_limit_ms, const double complexity, const TimeConfig& config) {
    TimeBudget budget;
    budget.hard_ms = std::max<std::int64_t>(1, time_limit_ms - config.safety_margin_ms);
    budget.soft_ms = std::clamp<std::int64_t>(
        static_cast<std::int64_t>(static_cast<double>(budget.hard_ms) * config.soft_fraction * complexity), 1,
        budget.hard_ms);
    return budget;
}

EvaluationFunctionEngine::EvaluationFunctionEngine(EngineConfig config) : config_(config), evaluator_(config.weights) {}

std::string EvaluationFunctionEngine::name() const {
    return "Kadoka Evaluation Function v1";
}

shogi::SearchResult EvaluationFunctionEngine::search(const shogi::Position& position,
                                                     const shogi::SearchLimits& limits) {
    return run(position, limits, {});
}

shogi::SearchResult EvaluationFunctionEngine::search(const shogi::SearchRequest& request) {
    const auto positions = request.history.positions;
    if (positions.empty() || !shogi::detail::same_position(positions.back(), request.position))
        throw std::invalid_argument("search request history must end at the searched position");
    return run(request.position, request.limits, {positions.begin(), positions.end()});
}

shogi::SearchResult EvaluationFunctionEngine::run(const shogi::Position& position, const shogi::SearchLimits& limits,
                                                  std::vector<shogi::Position> history) {
    const auto started = std::chrono::steady_clock::now();
    const auto elapsed = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started)
            .count();
    };
    report_ = {};
    report_.complexity = position_complexity(position);
    const bool single_reply = shogi::generate_legal_moves(position).size() == 1;

    alpha_beta::SearchOptions options;
    const bool limited = limits.time_limit || limits.node_limit;
    options.max_depth = static_cast<int>(
        std::clamp<unsigned>(limits.depth_limit.value_or(limited ? 64 : config_.default_depth), 1, 64));
    constexpr auto kMaxNodes = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    options.node_limit =
        static_cast<std::int64_t>(std::clamp<std::uint64_t>(limits.node_limit.value_or(kMaxNodes), 1, kMaxNodes));
    if (limits.time_limit) {
        report_.budget = make_budget(limits.time_limit->count(), report_.complexity, config_.time);
        // 探索前の準備に使った時間を hard から引く。
        options.time_limit_ms = std::max<std::int64_t>(1, report_.budget->hard_ms - elapsed());
    }
    options.tt_entries = config_.tt_entries;
    options.quiescence_depth = config_.quiescence_depth;
    options.track_second_best = true;
    options.time_check_interval = config_.time_check_interval;
    options.history = std::move(history);
    options.stop_requested = [this] { return stop_.load(); };

    std::vector<search_confidence::IterationObservation> observations;
    std::optional<shogi::Move> at_soft;
    std::string observer_reason;
    options.on_iteration = [&](const alpha_beta::IterationInfo& info) {
        observations.push_back({info.depth, info.best_move, info.score, info.second_score, info.pv});
        report_.confidence = search_confidence::score_search_confidence(observations, config_.confidence);
        if (std::abs(info.score) > alpha_beta::kMateScore - 10000) {
            observer_reason = "mate_proven";
            return false;
        }
        if (!report_.budget)
            return true;
        if (single_reply) {
            observer_reason = "single_reply";
            return false;
        }
        // soft 到達前の最後の最善手を覚え、以後の変化を telemetry にする。
        if (elapsed() < report_.budget->soft_ms) {
            at_soft = info.best_move;
            return true;
        }
        if (config_.time.mode == TimeMode::ComplexityOnly) {
            observer_reason = "soft_complexity";
            return false;
        }
        if (config_.time.mode == TimeMode::ConfidenceAware &&
            observations.size() >= config_.time.minimum_observations &&
            report_.confidence->confidence >= config_.time.confidence_threshold) {
            observer_reason = "soft_confident";
            return false;
        }
        return true;
    };

    report_.result = alpha_beta::AlphaBetaSearch(evaluator_).search(position, options);
    stop_ = false;
    report_.elapsed_ms = elapsed();
    report_.nps =
        report_.result.nodes * 1000 / static_cast<std::uint64_t>(std::max<std::int64_t>(1, report_.elapsed_ms));
    report_.stop_reason = report_.result.stop_reason == alpha_beta::StopReason::Observer
                              ? observer_reason
                              : reason_name(report_.result.stop_reason);
    const auto& best = report_.result.best_move;
    report_.changed_after_soft = at_soft && best &&
                                 (at_soft->from != best->from || at_soft->to != best->to ||
                                  at_soft->drop_piece != best->drop_piece || at_soft->promote != best->promote);

    shogi::SearchResult out;
    if (best)
        out.best_move = *best;
    else
        out.action = shogi::EngineAction::Resign;
    out.score_cp = report_.result.score;
    out.nodes = report_.result.nodes;
    out.depth = static_cast<unsigned>(report_.result.depth_reached);
    out.info = "stop=" + report_.stop_reason;
    if (report_.confidence)
        out.info += " confidence=" + std::to_string(report_.confidence->confidence);
    return out;
}

best::Participant register_participant(best::ParticipantRegistry& registry, const EngineConfig& config) {
    auto search_config = handcrafted::weight_config(config.weights);
    search_config.emplace("tt_entries", std::to_string(config.tt_entries));
    search_config.emplace("quiescence_depth", std::to_string(config.quiescence_depth));
    search_config.emplace("default_depth", std::to_string(config.default_depth));

    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "evaluation_function";
    participant.layer = best::LayerType::raw;
    participant.model_id = kModelId;
    participant.model_version = kModelVersion;
    participant.search_config_hash = best::compute_config_hash(search_config);
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({
        {"mode", mode_name(config.time.mode)},
        {"safety_margin_ms", std::to_string(config.time.safety_margin_ms)},
        {"soft_fraction", std::to_string(config.time.soft_fraction)},
        {"confidence_threshold", std::to_string(config.time.confidence_threshold)},
        {"minimum_observations", std::to_string(config.time.minimum_observations)},
        {"time_check_interval", std::to_string(config.time_check_interval)},
    });
    participant.id = best::participant_id(participant);
    registry.register_participant(participant);
    return participant;
}

model_registry::ModelManifest register_model(model_registry::LocalModelRegistry& registry,
                                             const handcrafted::Weights& weights) {
    model_registry::ModelManifest manifest;
    manifest.model_id = kModelId;
    manifest.model_version = kModelVersion;
    manifest.model_type = "handcrafted_weights";
    manifest.artifact_format = "builtin_weights";
    // hash の "sha256:" 接頭辞を除く。
    manifest.artifact_sha256 = best::compute_config_hash(handcrafted::weight_config(weights)).substr(7);
    manifest.source_kind = "bundled";
    manifest.source_reference = "tools/handcrafted_evaluator";
    manifest.license = "LICENSING.md";
    manifest.runtime_id = "kadoka-cpp";
    registry.add(manifest);
    return manifest;
}

} // namespace kadoka::search_time
