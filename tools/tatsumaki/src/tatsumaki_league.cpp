#include "kadoka/tatsumaki/tatsumaki_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::tatsumaki {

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
  "責務": { "anchors_text": "anchor の集合を config hash に入れる固定の文字列にする" },
  "引数": { "model": "anchor の集合" },
  "戻り値": { "text": "色・駒種・升・重みを ; で連結した文字列" }
}
*/
std::string anchors_text(const AffinityModel& model) {
    std::string text;
    for (const Anchor& anchor : model.anchors) {
        text += std::to_string(static_cast<int>(anchor.color)) + ":" + std::to_string(static_cast<int>(anchor.piece)) +
                ":" + std::to_string(static_cast<int>(anchor.square.file)) + "-" +
                std::to_string(static_cast<int>(anchor.square.rank)) + ":" + std::to_string(anchor.weight) + ";";
    }
    return text;
}

} // namespace

/*
{
  "責務": { "make_tatsumaki_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "引数": { "config": "個体の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_tatsumaki_participant(const TatsumakiConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    const std::string family =
        config.territory_enabled ? std::string(kTatsumakiRegistryId) : std::string(kTatsumakiGenericBaseRegistryId);
    participant.family = family;
    participant.layer = best::LayerType::raw;
    participant.model_id = family;
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"search_depth", std::to_string(config.search_depth)},
        {"node_budget", std::to_string(config.node_budget)},
        {"affinity_weight_cp", std::to_string(config.affinity_weight_cp)},
        {"affinity_bonus_cap_cp", std::to_string(config.affinity_bonus_cap_cp)},
        {"safety_floor_cp", std::to_string(config.safety_floor_cp)},
        {"recovery_bonus_cp", std::to_string(config.recovery_bonus_cp)},
        {"recovery_bonus_cap_cp", std::to_string(config.recovery_bonus_cap_cp)},
        {"territory_enabled", config.territory_enabled ? "true" : "false"},
        {"anchors", anchors_text(config.model)},
        {"thresholds", std::to_string(config.thresholds.core) + "," + std::to_string(config.thresholds.branch) + "," +
                           std::to_string(config.thresholds.outside) + "," +
                           std::to_string(config.thresholds.descendant_ply)},
        {"evaluator", "material"},
        {"branch_policy", config.branch_policy ? config.branch_policy->serialize() : std::string()},
        {"branch_bonus_cp", std::to_string(config.branch_bonus_cp)},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

// {
//   責務: [make_pure_participant: 版の定義を確かめて Pure/Reference の個体を作る],
//   引数: [name: 版の識別子] [config: 探索の設定] [book_text: 定跡の内容],
//   戻り値: [participant: 個体],
//   エラー: [std::invalid_argument: 版の定義と合わない]
// }
best::Participant make_pure_participant(std::string_view name, const TatsumakiConfig& config,
                                        std::string_view book_text) {
    const bool book_only = name == kPureKamaitachiBookId;
    const bool territory_only = name == kPureKamaitachiTerritoryId;
    if (!book_only && !territory_only && name != kPureKamaitachiSpecializationId) {
        throw std::invalid_argument("unknown pure kamaitachi variant");
    }
    if (config.territory_enabled == book_only || (territory_only && !book_text.empty())) {
        throw std::invalid_argument("config or book does not match the pure kamaitachi variant");
    }
    best::Participant participant = make_tatsumaki_participant(config);
    participant.family = std::string(name);
    participant.model_id = std::string(name);
    participant.search_config_hash =
        best::compute_config_hash({{"search", participant.search_config_hash}, {"book", std::string(book_text)}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_tatsumaki_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_tatsumaki_participant(best::ParticipantRegistry& registry, const TatsumakiConfig& config) {
    best::Participant participant = make_tatsumaki_participant(config);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_tatsumaki_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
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
LeagueRun run_tatsumaki_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                               const runtime::MatchLimits& limits, const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("tatsumaki league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("tatsumaki league entrant must have an engine");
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
        entry.history.push_back(opening);
        for (const Move& move : played.accepted_moves) {
            entry.history.push_back(entry.history.back().after_move(move));
        }
        run.games.push_back(std::move(entry));
    }
    return run;
}

} // namespace kadoka::shogi::tatsumaki
