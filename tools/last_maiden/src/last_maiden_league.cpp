#include "kadoka/last_maiden/last_maiden_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::last_maiden {

namespace {

// {
//   責務: [result_name: 対局結果を保存用の名前にする],
//   引数: [result: 対局結果],
//   戻り値: [name: 固定名],
//   副作用: [なし],
//   エラー: [なし]
// }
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

// {
//   責務: [make_last_maiden_participant: 設定と頻度表から登録個体を作る],
//   処理: [
//     "family と model_id に Registry ID、種別 classical、層 raw を入れる",
//     "設定と頻度表の指紋を compute_config_hash に入れる",
//     "orchestrator と時間設定の hash を作り、participant_id で ID を作る"
//   ],
//   引数: [options: 設定] [table: 頻度表],
//   戻り値: [participant: hash と ID を設定した個体],
//   副作用: [なし],
//   エラー: [設定が不正なら invalid_argument]
// }
best::Participant make_last_maiden_participant(const LastMaidenOptions& options, const FrequencyTable& table) {
    validate_options(options);
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = kLastMaidenRegistryId;
    participant.layer = best::LayerType::raw;
    participant.model_id = kLastMaidenRegistryId;
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"seed", std::to_string(options.seed)},
        {"preset", preset_name(options.preset)},
        {"reanalysis_depth", std::to_string(options.reanalysis_depth)},
        {"default_node_limit", std::to_string(options.default_node_limit)},
        {"horizon_max_plies", std::to_string(options.horizon_max_plies)},
        {"prior_alpha", std::to_string(options.rarity.prior_alpha)},
        {"epsilon", std::to_string(options.rarity.epsilon)},
        {"min_samples", std::to_string(options.rarity.min_samples)},
        {"colonized_threshold", std::to_string(options.rarity.colonized_threshold)},
        {"discovery_credit_limit", std::to_string(options.rarity.discovery_credit_limit)},
        {"discovery_bonus", std::to_string(options.rarity.discovery_bonus)},
        {"common_probability", std::to_string(options.rarity.common_probability)},
        {"rare_probability", std::to_string(options.rarity.rare_probability)},
        {"table_fingerprint", table.fingerprint()},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

// {
//   責務: [register_last_maiden_participant: 個体を作って共通 Registry へ登録する],
//   処理: ["make_last_maiden_participant で個体を作り、register_participant で登録する"],
//   引数: [registry: 登録先] [options: 設定] [table: 頻度表],
//   戻り値: [participant: 登録した個体],
//   副作用: [registry に個体が追加される],
//   エラー: [同じ ID が登録済み、または個体が不正なら invalid_argument]
// }
best::Participant register_last_maiden_participant(best::ParticipantRegistry& registry,
                                                   const LastMaidenOptions& options, const FrequencyTable& table) {
    best::Participant participant = make_last_maiden_participant(options, table);
    registry.register_participant(participant);
    return participant;
}

// {
//   責務: [run_last_maiden_league: 個体を登録し、ai_league の計画どおりに headless 対局する],
//   処理: [
//     "個体数と Engine を検証し、Registry へ登録する",
//     "create_schedule で総当たりを作る",
//     "各局を run_headless_match で対局し、ログを作る"
//   ],
//   引数: [entrants: 個体と Engine] [options: 対局計画] [limits: 対局上限] [opening: 開始局面],
//   戻り値: [run: Registry の保存形式と対局ログ],
//   副作用: [Engine の search が呼ばれる],
//   エラー: [個体が2件未満、Engine が空、または個体が不正なら invalid_argument]
// }
LeagueRun run_last_maiden_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                                 const runtime::MatchLimits& limits, const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("last_maiden league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("last_maiden league entrant must have an engine");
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

} // namespace kadoka::shogi::last_maiden
