#include "kadoka/naive_bayes/naive_bayes_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::naive_bayes {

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
  "責務": { "make_naive_bayes_participant": "設定から ParticipantRegistry に登録する競技個体を作る（#481）" },
  "引数": { "config": "個体の学習データと換算の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "補足": ["モデルの特徴 schema と平滑化を hash に入れ、特徴を変えたら ID が変わるようにする"]
}
*/
best::Participant make_naive_bayes_participant(const NaiveBayesConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kNaiveBayesRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kNaiveBayesRegistryId);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"corpus_seed", std::to_string(config.corpus_seed)},
        {"corpus_games", std::to_string(config.corpus_games)},
        {"corpus_max_plies", std::to_string(config.corpus_max_plies)},
        {"score_scale_cp", std::to_string(config.score_scale_cp)},
        {"features", "material_diff,in_check,stm_hand,opp_hand,king_advance"},
        {"smoothing", "laplace_alpha_1"},
        {"training_data", "self_play_random_legal"},
        {"split", "per_game_heldout_mod4_eq3"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_naive_bayes_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_naive_bayes_participant(best::ParticipantRegistry& registry,
                                                   const NaiveBayesConfig& config) {
    best::Participant participant = make_naive_bayes_participant(config);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_naive_bayes_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "処理": [
    "個体数と Engine を検証し、Registry へ登録する",
    "create_schedule で先後バランス済みの総当たりを作る",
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
LeagueRun run_naive_bayes_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                                 const runtime::MatchLimits& limits, const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("naive bayes league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("naive bayes league entrant must have an engine");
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

} // namespace kadoka::shogi::naive_bayes
