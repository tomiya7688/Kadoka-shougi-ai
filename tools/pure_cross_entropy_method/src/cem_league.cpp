#include "kadoka/cem/cem_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::cem {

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
  "責務": { "make_cem_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "種別 classical・層 raw・Registry ID の family と model_id を設定する",
    "予算・固定深さ・分布の設定を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "config": "個体の予算と分布の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_cem_participant(const CemEngineConfig& config) {
    const CrossEntropyConfig& dist = config.distribution;
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kCemRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kCemRegistryId);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"seed", std::to_string(dist.seed)},
        {"default_node_limit", std::to_string(config.default_node_limit)},
        {"minimax_depth", std::to_string(config.minimax_depth)},
        {"samples_per_iteration", std::to_string(dist.samples_per_iteration)},
        {"elite_fraction", std::to_string(dist.elite_fraction)},
        {"smoothing", std::to_string(dist.smoothing)},
        {"exploration_floor", std::to_string(dist.exploration_floor)},
        {"max_iterations", std::to_string(dist.max_iterations)},
        {"adapt_distribution", dist.adapt_distribution ? "1" : "0"},
        {"evaluator", "material"},
        {"repetition", "core_adjudicate_repetition"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_cem_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_cem_participant(best::ParticipantRegistry& registry, const CemEngineConfig& config) {
    best::Participant participant = make_cem_participant(config);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_cem_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "処理": [
    "個体数と Engine を検証し、Registry へ登録する",
    "create_schedule で先後バランス済みの総当たりを作る",
    "各局を開始局面から run_headless_match で対局し、ログを作る"
  ],
  "引数": {
    "entrants": "個体と Engine",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・個体が不正" }
}
*/
LeagueRun run_cem_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                         const runtime::MatchLimits& limits, const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("cem league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("cem league entrant must have an engine");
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

} // namespace kadoka::shogi::cem
