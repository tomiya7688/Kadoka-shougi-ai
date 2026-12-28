#include "kadoka/thompson/thompson_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::thompson {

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
  "責務": { "truncation_name": "打ち切りの扱いを設定 hash 用の固定名にする" },
  "引数": { "policy": "打ち切りの扱い" },
  "戻り値": { "name": "固定名" }
}
*/
const char* truncation_name(TruncationPolicy policy) {
    switch (policy) {
    case TruncationPolicy::Half:
        return "half";
    case TruncationPolicy::Exclude:
        return "exclude";
    case TruncationPolicy::Pessimistic:
        return "pessimistic";
    case TruncationPolicy::Optimistic:
        return "optimistic";
    }
    return "unknown";
}

} // namespace

/*
{
  "責務": { "make_thompson_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "引数": { "config": "個体の予算と乱数の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_thompson_participant(const ThompsonEngineConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kThompsonRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kThompsonRegistryId);
    participant.model_version = "v2";
    std::map<std::string, std::string> search_config{
        {"seed", std::to_string(config.seed)},
        {"default_node_limit", std::to_string(config.default_node_limit)},
        {"max_rollout_plies", std::to_string(config.max_rollout_plies)},
        {"score_scale_cp", std::to_string(config.score_scale_cp)},
        {"prior", "beta_1_1"},
        {"repetition", "core_adjudicate_repetition"},
    };
    // 既定の Half は純粋参照版。別の扱いは設定を足して別参加者にする
    if (config.truncation != TruncationPolicy::Half) {
        search_config.emplace("truncation", truncation_name(config.truncation));
    }
    participant.search_config_hash = best::compute_config_hash(search_config);
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_thompson_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_thompson_participant(best::ParticipantRegistry& registry,
                                                const ThompsonEngineConfig& config) {
    best::Participant participant = make_thompson_participant(config);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_thompson_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "引数": {
    "entrants": "個体と Engine",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" }
}
*/
LeagueRun run_thompson_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                              const runtime::MatchLimits& limits, const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("thompson league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("thompson league entrant must have an engine");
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

} // namespace kadoka::shogi::thompson
