#include "kadoka/successor/sf_gpi_league.hpp"

#include <map>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::shogi::successor {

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
  "責務": { "config_summary": "policy の M_i と報酬の重み w を、設定 hash に入れる固定の文字列にする" },
  "処理": ["policy を順に、行列の要素を空白区切りで並べ、最後に w を並べる", "要素は std::to_string で書く（同じ値なら同じ文字列）"],
  "引数": { "config": "policy の集合と報酬の重み" },
  "戻り値": { "summary": "設定の要約文字列" }
}
*/
std::string config_summary(const SuccessorFeatureGpiConfig& config) {
    std::string summary;
    for (const PolicyMatrix& policy : config.policies) {
        for (const auto& row : policy) {
            for (double value : row) {
                summary += std::to_string(value) + " ";
            }
        }
        summary += "| ";
    }
    summary += "w:";
    for (double weight : config.reward_weights) {
        summary += " " + std::to_string(weight);
    }
    return summary;
}

} // namespace

/*
{
  "責務": { "make_gpi_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "policy の M_i と報酬の重み w を search_config_hash に入れる（値が変われば ID が変わる）",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "config": "policy の集合と報酬の重み" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_gpi_participant(const SuccessorFeatureGpiConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kSuccessorFeatureGpiRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kSuccessorFeatureGpiRegistryId);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"policies", std::to_string(config.policies.size())},
        {"policy_matrices", config_summary(config)},
        {"feature_dim", std::to_string(kFeatureDim)},
        {"history", "unused"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_gpi_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_gpi_participant(best::ParticipantRegistry& registry,
                                           const SuccessorFeatureGpiConfig& config) {
    best::Participant participant = make_gpi_participant(config);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_gpi_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "処理": [
    "個体数と Engine を検証し、Registry へ登録する",
    "create_schedule で先後バランス済みの総当たりを作る（先後交換の対局を含む）",
    "各局を開始局面から run_headless_match で対局し、ログを作る"
  ],
  "引数": {
    "entrants": "個体と Engine（2 件以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "副作用": { "Engine": "search が呼ばれる" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・個体が不正" }
}
*/
GpiLeagueRun run_gpi_league(const std::vector<GpiLeagueEntrant>& entrants, const league::SchedulerOptions& options,
                            const runtime::MatchLimits& limits, const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("gpi league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const GpiLeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("gpi league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);

    GpiLeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    for (const league::MatchConfig& match : schedule) {
        const runtime::MatchResult played = runtime::run_headless_match(
            *engines.at(match.black.value), *engines.at(match.white.value), opening, limits);
        GpiLeagueGameLog entry;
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

GpiProvenance make_gpi_provenance(const SuccessorFeatureGpiConfig& config, std::string_view recipe_config_hash) {
    GpiProvenance provenance;
    // 個体の search_config_hash を再計算せず、登録時と同じ値を使う。
    provenance.gpi_config_hash = make_gpi_participant(config).search_config_hash;
    if (recipe_config_hash.empty()) {
        // 学習 recipe が無い間は暫定 preset（#552）として扱う。
        provenance.source = "preset";
    } else {
        provenance.source = "trained";
        provenance.recipe_config_hash = std::string(recipe_config_hash);
    }
    return provenance;
}

} // namespace kadoka::shogi::successor
