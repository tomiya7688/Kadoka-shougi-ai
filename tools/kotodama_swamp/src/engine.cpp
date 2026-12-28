#include "kadoka/kotodama_swamp/engine.hpp"

#include "kadoka/usi.hpp"

#include <span>
#include <stdexcept>

namespace kadoka::shogi::kotodama {

KotodamaEngine::KotodamaEngine(std::shared_ptr<const RuleBundle> bundle, KotodamaConfig config)
    : bundle_(std::move(bundle)), config_(config) {
    if (!bundle_) {
        throw std::invalid_argument("kotodama engine needs a rule bundle");
    }
    (void)validate_bundle(*bundle_);
}

std::string KotodamaEngine::name() const {
    return std::string(kKotodamaRegistryId);
}

SearchResult KotodamaEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(single, 1)}};
    return search(request);
}

bool KotodamaEngine::history_aware() const {
    return true;
}

SearchResult KotodamaEngine::search(const SearchRequest& request) {
    DecisionOptions options;
    options.seed = config_.seed;
    options.conflict = config_.conflict;
    options.extraction.node_limit = request.limits.node_limit ? request.limits.node_limit : config_.default_node_limit;
    options.extraction.time_limit = request.limits.time_limit;
    DecisionTrace trace = decide(request.position, request.history.positions, *bundle_, options, &cancel_);
    ++decisions_;
    std::string verification = "replay=skipped";
    if (config_.verify_replay) {
        const ReplayReport report = replay_trace(trace, true);
        verification = report.ok ? "replay=ok" : "replay=MISMATCH";
        if (!report.ok) {
            ++replay_failures_;
        }
    }
    SearchResult result;
    result.nodes = trace.nodes;
    result.depth = 1;
    result.score_cp = 0;
    if (trace.selected.empty()) {
        result.action = EngineAction::Resign;
    } else {
        const std::optional<Move> move = move_from_usi(request.position, trace.selected);
        if (!move) {
            throw std::logic_error("selected move is not legal: " + trace.selected);
        }
        result.best_move = *move;
    }
    result.info = "kotodama_poison_swamp rules=" + trace.bundle_version + "#" + trace.bundle_hash +
                  " stop=" + trace.stop_reason + " " + verification + " selected=" + trace.selected;
    last_trace_ = std::move(trace);
    return result;
}

const std::optional<DecisionTrace>& KotodamaEngine::last_trace() const noexcept {
    return last_trace_;
}

std::uint64_t KotodamaEngine::decisions() const noexcept {
    return decisions_;
}

std::uint64_t KotodamaEngine::replay_failures() const noexcept {
    return replay_failures_;
}

void KotodamaEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

void KotodamaEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

best::Participant make_kotodama_participant(const RuleBundle& bundle, const KotodamaConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kKotodamaRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kKotodamaRegistryId);
    participant.model_version = bundle.version;
    participant.search_config_hash = best::compute_config_hash({
        {"seed", std::to_string(config.seed)},
        {"default_node_limit", std::to_string(config.default_node_limit)},
        {"bundle_hash", bundle_hash(bundle)},
        {"decision",
         config.conflict == ConflictPolicy::Grounded ? "grounded_argumentation_lexicographic" : "lexicographic_sides"},
        {"tiebreak", "seeded_fnv1a"},
        {"numeric_evaluation", "none"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

best::Participant register_kotodama_participant(best::ParticipantRegistry& registry, const RuleBundle& bundle,
                                                const KotodamaConfig& config) {
    best::Participant participant = make_kotodama_participant(bundle, config);
    registry.register_participant(participant);
    return participant;
}

} // namespace kadoka::shogi::kotodama
