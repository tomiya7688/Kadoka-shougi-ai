#include "kadoka/league_database_go/league_database_go_league.hpp"

#include "kadoka/usi.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::league_db_go {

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

} // namespace

/*
{
  "責務": { "make_league_database_go_participant": "構成要素・重み・snapshot から ParticipantRegistry に登録する個体を作る" },
  "引数": {
    "config": "構成要素と重み",
    "snapshot": "個体が参照する snapshot"
  },
  "戻り値": { "participant": "設定と ID を入れた個体" }
}
*/
best::Participant make_league_database_go_participant(const LeagueDatabaseGoConfig& config,
                                                      const LeagueDBSnapshot& snapshot) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kLeagueDatabaseGoRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(component_name(config.component));
    participant.model_version = "v1";
    const std::string embedding =
        config.embedder ? config.embedder->id() + ":" + std::to_string(config.w_embedding) : std::string("none");
    participant.search_config_hash = best::compute_config_hash({
        {"component", std::string(component_name(config.component))},
        {"pin_mode", config.pin_mode == PinMode::Frozen ? "frozen" : "live"},
        {"data_access_policy", "FULL_LEAGUE_SNAPSHOT"},
        {"snapshot_id", snapshot.snapshot_id},
        {"snapshot_checksum", snapshot.checksum},
        {"w_structural", std::to_string(config.w_structural)},
        {"w_local", std::to_string(config.w_local)},
        {"w_strategic", std::to_string(config.w_strategic)},
        {"reanalysis_weight", std::to_string(config.reanalysis_weight)},
        {"confidence_k", std::to_string(config.confidence_k)},
        {"score_scale_cp", std::to_string(config.score_scale_cp)},
        {"tie_break", "games_wins_usi"},
        {"embedding", embedding},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "single_pass"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_league_database_go_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": {
    "registry": "登録先の共通 Registry",
    "config": "構成要素と重み",
    "snapshot": "参照する snapshot"
  },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_league_database_go_participant(best::ParticipantRegistry& registry,
                                                          const LeagueDatabaseGoConfig& config,
                                                          const LeagueDBSnapshot& snapshot) {
    best::Participant participant = make_league_database_go_participant(config, snapshot);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_league_database_go_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "引数": {
    "entrants": "個体と Engine",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" }
}
*/
LeagueRun run_league_database_go_league(const std::vector<LeagueEntrant>& entrants,
                                        const league::SchedulerOptions& options, const runtime::MatchLimits& limits,
                                        const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("league database go league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("league database go entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);

    LeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    for (const league::MatchConfig& match : schedule) {
        const runtime::MatchResult played = runtime::run_headless_match(
            *engines.at(match.black.value), *engines.at(match.white.value), opening, limits);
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
    }
    return run;
}

/*
{
  "責務": { "reanalysis_entries_from_relabel": "relabeler の再評価記録を snapshot へ取り込む形にする" },
  "引数": { "record": "再評価の記録", "timestamp": "再評価した時刻", "game_id": "元の対局 ID" },
  "戻り値": { "entries": "成功した評価の列" }
}
*/
std::vector<ReanalysisEntry> reanalysis_entries_from_relabel(const relabel::RelabelRecord& record,
                                                             std::int64_t timestamp, std::uint64_t game_id) {
    std::vector<ReanalysisEntry> entries;
    for (const relabel::RelabelEvaluation& evaluation : record.evaluations) {
        if (evaluation.status != relabel::RelabelEvaluationStatus::completed || !evaluation.search_result ||
            evaluation.search_result->action != EngineAction::Move) {
            continue;
        }
        const SearchResult& result = *evaluation.search_result;
        entries.push_back(ReanalysisEntry{record.source.position_sfen, move_to_usi(result.best_move), result.score_cp,
                                          result.depth, result.nodes, evaluation.participant.value, timestamp,
                                          game_id});
    }
    return entries;
}

} // namespace kadoka::shogi::league_db_go
