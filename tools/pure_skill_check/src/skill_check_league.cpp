#include "kadoka/skill_check/skill_check_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::skill_check {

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
  "責務": { "skill_table_text": "技能表を「id=値」を id 順に連結した文字列にする（hash 用）" },
  "引数": { "sheet": "技能表" },
  "戻り値": { "text": "連結した文字列" }
}
*/
std::string skill_table_text(const SkillSheet& sheet) {
    std::string text;
    for (const auto& [id, value] : sheet.values()) {
        if (!text.empty()) {
            text += ',';
        }
        text += id + "=" + std::to_string(value);
    }
    return text;
}

} // namespace

/*
{
  "責務": { "make_skill_check_participant": "参照個体の名前と設定から ParticipantRegistry に登録する競技個体を作る" },
  "引数": { "reference": "参照個体の名前", "config": "探索器の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_skill_check_participant(std::string_view reference, const SkillCheckReasonerConfig& config) {
    // 未知の参照個体名はここで例外になる（結果は捨てる）。
    (void)make_reasoner_config(reference, config.seed);
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(reference);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(reference);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"seed", std::to_string(config.seed)},
        {"node_budget", std::to_string(config.node_budget)},
        {"critical_bonus_nodes", std::to_string(config.critical_bonus_nodes)},
        {"gate_tools", config.gate_tools ? "true" : "false"},
        {"gate_execution", config.gate_execution ? "true" : "false"},
        {"critical_max_roll", std::to_string(config.rules.critical_max_roll)},
        {"fumble_min_roll", std::to_string(config.rules.fumble_min_roll)},
        {"critical_enabled", config.rules.critical_enabled ? "true" : "false"},
        {"fumble_enabled", config.rules.fumble_enabled ? "true" : "false"},
        {"skills", skill_table_text(config.skills)},
        {"evaluator", "material_or_legal_order"},
        {"repetition", "core_adjudicate_repetition"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_skill_check_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "reference": "参照個体の名前", "config": "探索器の設定" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_skill_check_participant(best::ParticipantRegistry& registry, std::string_view reference,
                                                   const SkillCheckReasonerConfig& config) {
    best::Participant participant = make_skill_check_participant(reference, config);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_skill_check_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "引数": {
    "entrants": "個体と Engine（2 件以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" }
}
*/
SkillCheckLeagueRun run_skill_check_league(const std::vector<SkillCheckLeagueEntrant>& entrants,
                                           const league::SchedulerOptions& options, const runtime::MatchLimits& limits,
                                           const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("skill check league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const SkillCheckLeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("skill check league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);

    SkillCheckLeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    for (const league::MatchConfig& match : schedule) {
        const runtime::MatchResult played = runtime::run_headless_match(
            *engines.at(match.black.value), *engines.at(match.white.value), opening, limits);
        SkillCheckLeagueGameLog entry;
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

} // namespace kadoka::shogi::skill_check
