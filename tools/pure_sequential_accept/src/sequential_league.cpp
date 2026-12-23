#include "kadoka/sequential_accept/sequential_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::sequential_accept {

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

} /* namespace */

/*
{
  "責務": { "make_sequential_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "順序・閾値・周回・質問数の上限を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "config": "個体の順序・閾値・上限の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "補足": ["学習を持たないため classical とする（#322 の純粋基準）"]
}
*/
best::Participant make_sequential_participant(const SequentialConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kSequentialRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kSequentialRegistryId);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"seed", std::to_string(config.seed)},
        {"order", config.order == CandidateOrder::Canonical ? "canonical"
                  : config.order == CandidateOrder::Reverse ? "reverse"
                                                            : "seeded"},
        {"base_threshold_cp", std::to_string(config.base_threshold_cp)},
        {"lap_relax_cp", std::to_string(config.lap_relax_cp)},
        {"max_laps", std::to_string(config.max_laps)},
        {"max_questions", std::to_string(config.max_questions)},
        {"judge", "material_2ply_core_terminal_repetition"},
        {"fallback", "canonical_first_legal"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_sequential_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_sequential_participant(best::ParticipantRegistry& registry, const SequentialConfig& config) {
    best::Participant participant = make_sequential_participant(config);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_sequential_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "処理": [
    "2 個体未満なら std::invalid_argument を投げる",
    "個体を Registry へ登録し、league::create_schedule の計画を作る",
    "計画どおりに runtime::run_headless_match で対局し、結果を記録する"
  ],
  "引数": {
    "entrants": "個体と Engine",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "エラー": { "std::invalid_argument": "個体が 2 未満、または Engine が空" }
}
*/
SequentialLeagueRun run_sequential_league(const std::vector<SequentialLeagueEntrant>& entrants,
                                          const league::SchedulerOptions& options, const runtime::MatchLimits& limits,
                                          const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("sequential league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const SequentialLeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("sequential league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);

    SequentialLeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    for (const league::MatchConfig& match : schedule) {
        const runtime::MatchResult played = runtime::run_headless_match(
            *engines.at(match.black.value), *engines.at(match.white.value), opening, limits);
        SequentialLeagueGameLog entry;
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

} /* namespace kadoka::shogi::sequential_accept */
