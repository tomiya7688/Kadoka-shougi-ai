#include "kadoka/tobiuo/shinkansen_tobiuo_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::tobiuo {

namespace {

// {
//   責務: [result_name: 対局結果を保存用の名前にする],
//   引数: [result: 対局結果],
//   戻り値: [name: 固定名],
//   処理: [1: 結果ごとの固定名を返す]
// }
const char* result_name(shogi::runtime::GameResult result) {
    switch (result) {
    case shogi::runtime::GameResult::BlackWin:
        return "black_win";
    case shogi::runtime::GameResult::WhiteWin:
        return "white_win";
    case shogi::runtime::GameResult::Draw:
        return "draw";
    case shogi::runtime::GameResult::ReplayRequired:
        return "replay_required";
    case shogi::runtime::GameResult::Unresolved:
        return "unresolved";
    }
    return "unknown";
}

} // namespace

// {
//   責務: [run_shinkansen_tobiuo_league: 個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する],
//   処理: [
//     "個体数と Engine を検証し、Registry へ登録する",
//     "create_schedule で総当たりの計画を作る",
//     "各局を run_headless_match で対局し、ログを作る"
//   ],
//   引数: [entrants: 個体と Engine] [options: 対局計画] [limits: 対局上限] [opening: 開始局面],
//   戻り値: [run: Registry の保存形式と対局ログ],
//   副作用: [Engine の search が呼ばれる],
//   エラー: [個体が2件未満、Engine が空、個体が不正なら std::invalid_argument]
// }
LeagueRun run_shinkansen_tobiuo_league(const std::vector<LeagueEntrant>& entrants,
                                       const league::SchedulerOptions& options,
                                       const shogi::runtime::MatchLimits& limits, const shogi::Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("shinkansen tobiuo league needs at least two entrants");
    }
    kadoka::best::ParticipantRegistry registry;
    std::map<std::string, shogi::Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("shinkansen tobiuo league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);

    LeagueRun run;
    run.registry_text = kadoka::best::serialize_registry(registry);
    for (const league::MatchConfig& match : schedule) {
        const shogi::runtime::MatchResult played = shogi::runtime::run_headless_match(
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

} // namespace kadoka::tobiuo
