#include "kadoka/gbm/gradient_boosting_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::gbm {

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
  "責務": { "make_gradient_boosting_participant": "学習済みモデルと設定から ParticipantRegistry に登録する競技個体を作る" },
  "引数": {
    "model": "学習済みモデル",
    "config": "Engine の予算の設定",
    "training": "学習の記録"
  },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_gradient_boosting_participant(const GradientBoostingModel& model,
                                                     const GradientBoostingEngineConfig& config,
                                                     const std::map<std::string, std::string>& training) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kGradientBoostingRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kGradientBoostingRegistryId);
    participant.model_version = "v1";
    // モデルの保存形式そのものの hash を入れ、木の一つでも違えば別個体にする
    std::map<std::string, std::string> settings{
        {"model_sha256", best::compute_config_hash({{"model_text", serialize_model(model)}})},
        {"default_node_limit", std::to_string(config.default_node_limit)},
        {"score_scale_cp", std::to_string(config.score_scale_cp)},
        {"feature_schema", std::to_string(kFeatureSchemaVersion)},
        {"evaluator", "learned_gradient_boosting"},
        {"repetition", "core_adjudicate_repetition"},
    };
    for (const auto& [key, value] : training) {
        settings["train." + key] = value;
    }
    participant.search_config_hash = best::compute_config_hash(settings);
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_gradient_boosting_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": {
    "registry": "登録先の共通 Registry",
    "model": "学習済みモデル",
    "config": "Engine の予算の設定",
    "training": "学習の記録"
  },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_gradient_boosting_participant(best::ParticipantRegistry& registry,
                                                         const GradientBoostingModel& model,
                                                         const GradientBoostingEngineConfig& config,
                                                         const std::map<std::string, std::string>& training) {
    best::Participant participant = make_gradient_boosting_participant(model, config, training);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_gradient_boosting_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "引数": {
    "entrants": "個体と Engine",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" }
}
*/
LeagueRun run_gradient_boosting_league(const std::vector<LeagueEntrant>& entrants,
                                       const league::SchedulerOptions& options, const runtime::MatchLimits& limits,
                                       const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("gradient boosting league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("gradient boosting league entrant must have an engine");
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

} // namespace kadoka::shogi::gbm
