#include "kadoka/hyper_fast/hyper_fast_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::hyper_fast {

namespace {

/*
{
  "責務": { "result_name": "対局結果を保存用の名前にする" },
  "引数": { "result": "対局結果" },
  "戻り値": { "name": "固定名" }
}
*/
const char* result_name(runtime::GameResult result) {
    switch (result) {
    case runtime::GameResult::BlackWin:
        return "black_win";
    case runtime::GameResult::WhiteWin:
        return "white_win";
    case runtime::GameResult::Draw:
        return "draw";
    case runtime::GameResult::ReplayRequired:
        return "replay_required";
    case runtime::GameResult::Unresolved:
        return "unresolved";
    }
    return "unknown";
}

/*
{
  "責務": { "final_result_for": "対局結果を、指定の手番から見た win・loss・draw にする" },
  "引数": { "result": "対局結果", "side": "手番（b か w）" },
  "戻り値": { "name": "win・loss・draw・unresolved" }
}
*/
std::string final_result_for(runtime::GameResult result, const std::string& side) {
    if (result == runtime::GameResult::Draw) {
        return "draw";
    }
    if (result == runtime::GameResult::BlackWin) {
        return side == "b" ? "win" : "loss";
    }
    if (result == runtime::GameResult::WhiteWin) {
        return side == "w" ? "win" : "loss";
    }
    return "unresolved";
}

/*
{
  "責務": { "play_schedule": "計画の対局を順に行い、ログを作る。collect が true なら Hyper Fast の判断記録を集める" },
  "引数": { "entrants": "個体と Engine", "options": "計画", "limits": "上限", "opening": "開始局面", "collect": "記録を集めるか" },
  "戻り値": { "run": "対局ログと記録" }
}
*/
LeagueRun play_schedule(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                        const runtime::MatchLimits& limits, const Position& opening, bool collect) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("hyper fast league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("hyper fast league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);

    LeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    for (const league::MatchConfig& match : schedule) {
        Engine* black = engines.at(match.black.value);
        Engine* white = engines.at(match.white.value);
        if (collect) {
            for (Engine* engine : {black, white}) {
                if (auto* hyper = dynamic_cast<HyperFastEngine*>(engine)) {
                    (void)hyper->take_trajectory_log();
                }
            }
        }
        const runtime::MatchResult played = runtime::run_headless_match(*black, *white, opening, limits);
        LeagueGameLog entry;
        entry.match_id = match.match_id;
        entry.black_id = match.black.value;
        entry.white_id = match.white.value;
        entry.seed = match.seed;
        entry.result = result_name(played.outcome.result);
        entry.plies = played.accepted_moves.size();
        entry.black_illegal = played.black_illegal_outputs;
        entry.white_illegal = played.white_illegal_outputs;
        run.games.push_back(std::move(entry));
        if (collect) {
            for (Engine* engine : {black, white}) {
                if (auto* hyper = dynamic_cast<HyperFastEngine*>(engine)) {
                    for (DecisionTrajectory& decision : hyper->take_trajectory_log()) {
                        decision.final_result = final_result_for(played.outcome.result, decision.side);
                        run.trajectories.push_back(std::move(decision));
                    }
                }
                if (black == white) {
                    break;
                }
            }
        }
    }
    return run;
}

} // namespace

/*
{
  "責務": { "make_hyper_fast_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "引数": { "config": "個体の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_hyper_fast_participant(const HyperFastConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kHyperFastRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kHyperFastRegistryId);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"ai_id", std::string(kHyperFastRegistryId)},
        {"primary_class", "search"},
        {"backend", "c"},
        {"training_required", "optional"},
        {"deterministic", config.fixed_work_units > 0 ? "true" : "false"},
        {"history_aware", "true"},
        {"supports_anytime_result", "true"},
        {"supports_candidate_trajectory", "true"},
        {"preset_id", std::to_string(config.preset_id)},
        {"fixed_work_units", std::to_string(config.fixed_work_units)},
        {"scan_only", config.scan_only ? "1" : "0"},
        {"c_core_version", hf_core_version()},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({
        {"default_time_ms", std::to_string(config.default_time_ms)},
        {"hard_deadline_ms", std::to_string(config.hard_deadline_ms)},
        {"budget_class", config.budget_class},
        {"hardware_profile", config.hardware_profile},
    });
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_hyper_fast_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_hyper_fast_participant(best::ParticipantRegistry& registry, const HyperFastConfig& config) {
    best::Participant participant = make_hyper_fast_participant(config);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_hyper_fast_league": "個体を登録し、ai_league の計画どおりに headless 対局する（公式 League）" },
  "引数": { "entrants": "個体と Engine", "options": "計画", "limits": "上限", "opening": "開始局面" },
  "戻り値": { "run": "Registry の保存形式と対局ログ" }
}
*/
LeagueRun run_hyper_fast_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                                const runtime::MatchLimits& limits, const Position& opening) {
    return play_schedule(entrants, options, limits, opening, false);
}

/*
{
  "責務": { "run_hyper_fast_data_generation_league": "data-generation League。対局しながら candidate trajectory を集める" },
  "引数": { "entrants": "個体と Engine", "options": "計画", "limits": "上限", "opening": "開始局面" },
  "戻り値": { "run": "対局ログと trajectories" }
}
*/
LeagueRun run_hyper_fast_data_generation_league(const std::vector<LeagueEntrant>& entrants,
                                                const league::SchedulerOptions& options,
                                                const runtime::MatchLimits& limits, const Position& opening) {
    return play_schedule(entrants, options, limits, opening, true);
}

kadoka::dataset::DatasetMetadata make_trajectory_dataset_metadata(const std::vector<DecisionTrajectory>& trajectories,
                                                                  const std::string& dataset_id,
                                                                  const std::string& created_at,
                                                                  const std::string& license,
                                                                  kadoka::dataset::DatasetRole role) {
    if (trajectories.empty()) {
        throw std::invalid_argument("empty trajectories have no dataset provenance");
    }
    const DatasetProvenance& first = trajectories.front().provenance;
    if (first.config_hash.empty()) {
        throw std::invalid_argument("trajectory without config hash");
    }
    for (const DecisionTrajectory& decision : trajectories) {
        const DatasetProvenance& p = decision.provenance;
        if (p.engine != first.engine || p.config_hash != first.config_hash ||
            p.c_core_version != first.c_core_version) {
            throw std::invalid_argument("mixed trajectory provenance in one dataset");
        }
    }
    kadoka::dataset::DatasetMetadata metadata;
    metadata.dataset_id = dataset_id;
    metadata.source_type = "self_play";
    metadata.generator_model_id = std::string(kHyperFastRegistryId);
    metadata.generator_model_version = first.c_core_version;
    // config_hash は best::compute_config_hash の "sha256:" 付きの形式なので、dataset registry の 64 桁 hex 形式へ直す（#503）
    const std::string kHashPrefix = "sha256:";
    std::string search_hash = first.config_hash;
    if (search_hash.rfind(kHashPrefix, 0) == 0) {
        search_hash.erase(0, kHashPrefix.size());
    }
    metadata.search_config_hash = search_hash;
    metadata.created_at = created_at;
    metadata.license = license;
    metadata.role = role;
    kadoka::dataset::validate_metadata(metadata);
    return metadata;
}

bool register_trajectory_dataset(kadoka::dataset::DatasetRegistry& registry,
                                 const std::vector<DecisionTrajectory>& trajectories, const std::string& dataset_id,
                                 const std::string& created_at, const std::string& license,
                                 kadoka::dataset::DatasetRole role) {
    return registry.add(make_trajectory_dataset_metadata(trajectories, dataset_id, created_at, license, role));
}

} // namespace kadoka::shogi::hyper_fast
