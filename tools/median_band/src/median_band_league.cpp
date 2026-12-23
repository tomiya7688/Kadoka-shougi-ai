#include "kadoka/median_band/median_band_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::median_band {

namespace {

/*
{
  "責務": "result_name: 対局結果を保存用の名前にする",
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

} /* namespace */

/*
{
  "責務": "make_median_band_participant: 設定から ParticipantRegistry に登録する競技個体を作る",
  "引数": { "options": "個体の予算・帯・乱数の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_median_band_participant(const MedianBandOptions& options) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = registry_id_for(options);
    participant.layer = best::LayerType::raw;
    participant.model_id = registry_id_for(options);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"depth", std::to_string(options.depth)},
        {"node_limit_per_move", std::to_string(options.node_limit_per_move)},
        {"total_node_limit", options.total_node_limit ? std::to_string(*options.total_node_limit) : "none"},
        {"band_width", std::to_string(options.band_width)},
        {"center", options.center == BandCenter::Score ? "score" : "rank"},
        {"safe_median", options.safe_median ? "true" : "false"},
        {"seed", std::to_string(options.seed)},
        {"repetition", "core_adjudicate_repetition"},
        {"terminal", "core_adjudicate_terminal_position"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash(
        {{"time_limit_ms", options.time_limit ? std::to_string(options.time_limit->count()) : "none"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": "register_median_band_participant: 個体を作って共通 ParticipantRegistry へ登録する",
  "引数": { "registry": "登録先の共通 Registry", "options": "個体の設定" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_median_band_participant(best::ParticipantRegistry& registry,
                                                   const MedianBandOptions& options) {
    best::Participant participant = make_median_band_participant(options);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": "run_median_band_league: 個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する",
  "引数": {
    "entrants": "個体と Engine（2 件以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" }
}
*/
LeagueRun run_median_band_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                                 const runtime::MatchLimits& limits, const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("median band league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("median band league entrant must have an engine");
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

} /* namespace kadoka::shogi::median_band */
