#include "kadoka/decision_tree/decision_tree_league.hpp"

#include "kadoka/best/manifest.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::decision_tree {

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
  "責務": { "run_decision_tree_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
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
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空" }
}
*/
LeagueRun run_decision_tree_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                                   const runtime::MatchLimits& limits, const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("decision tree league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("decision tree league entrant must have an engine");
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

/*
{
  "責務": { "AlphaBetaReferenceEngine::AlphaBetaReferenceEngine": "対照のノード上限を保持する" },
  "引数": { "node_limit": "1 手あたりのノード上限（1 以上）" },
  "エラー": { "std::invalid_argument": "ノード上限が 0 以下" }
}
*/
AlphaBetaReferenceEngine::AlphaBetaReferenceEngine(std::int64_t node_limit) : node_limit_(node_limit) {
    if (node_limit <= 0) {
        throw std::invalid_argument("alpha-beta reference node limit must be positive");
    }
}

/*
{
  "責務": { "AlphaBetaReferenceEngine::name": "対照の表示名を返す" },
  "戻り値": { "name": "alpha_beta_baseline" },
  "副作用": { "なし": "状態を変えない" }
}
*/
std::string AlphaBetaReferenceEngine::name() const {
    return "alpha_beta_baseline";
}

/*
{
  "責務": { "AlphaBetaReferenceEngine::search": "αβ探索で最善手を選ぶ（制限のノード数・時間を上限とする）" },
  "処理": [
    "制限のノード数が無ければ既定のノード上限を使う",
    "時間制限があれば 1 ms 以上の時間上限にする",
    "最善手が無ければ合法手の先頭を返す"
  ],
  "引数": { "position": "局面", "limits": "探索の制限" },
  "戻り値": { "result": "最善手・評価値・ノード数・深さ" },
  "副作用": { "なし": "探索は局面の複製で行う" }
}
*/
SearchResult AlphaBetaReferenceEngine::search(const Position& position, const SearchLimits& limits) {
    kadoka::alpha_beta::SearchOptions options;
    options.node_limit = limits.node_limit ? static_cast<std::int64_t>(*limits.node_limit) : node_limit_;
    if (limits.time_limit) {
        options.time_limit_ms = std::max<std::int64_t>(1, limits.time_limit->count());
    }
    const auto result = kadoka::alpha_beta::AlphaBetaSearch(evaluator_).search(position, options);
    SearchResult out;
    out.best_move = result.best_move ? *result.best_move : generate_legal_moves(position).front();
    out.score_cp = result.score;
    out.nodes = result.nodes;
    out.depth = static_cast<unsigned>(result.depth_reached);
    out.info = "alpha_beta_baseline";
    return out;
}

/*
{
  "責務": { "make_alpha_beta_reference_participant": "同予算の αβ 対照を ParticipantRegistry の個体として作る" },
  "処理": [
    "family と model_id に alpha_beta_reference を入れ、種別 classical・層 raw にする",
    "ノード上限と評価名を search_config_hash に入れ、個体 ID を生成する"
  ],
  "引数": { "node_limit": "1 手あたりのノード上限" },
  "戻り値": { "participant": "設定 hash と ID を設定した個体" },
  "エラー": { "std::invalid_argument": "ノード上限が 0 以下の時" }
}
*/
best::Participant make_alpha_beta_reference_participant(std::int64_t node_limit) {
    if (node_limit <= 0) {
        throw std::invalid_argument("alpha-beta reference node limit must be positive");
    }
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "alpha_beta_reference";
    participant.layer = best::LayerType::raw;
    participant.model_id = "alpha_beta_reference";
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"evaluator", "material"},
        {"node_limit", std::to_string(node_limit)},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::shogi::decision_tree
