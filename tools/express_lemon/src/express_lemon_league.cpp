#include "kadoka/express_lemon/express_lemon_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::express_lemon {

namespace {

/* {
  "責務": ["result_name: 対局結果を保存用の名前にする"],
  "引数": ["result: 対局結果"],
  "戻り値": ["name: 固定名"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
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

/* {
  "責務": ["register_express_lemon_participant: 設定から特急レモン号の個体を作り、共通 ParticipantRegistry へ登録する"],
  "引数": ["registry: 登録先の共通 Registry", "options: 個体の設定"],
  "戻り値": ["participant: 登録した個体"],
  "副作用": ["registry に個体が追加される"],
  "エラー": ["同じ ID が登録済みなら std::invalid_argument"]
} */
kadoka::best::Participant register_express_lemon_participant(kadoka::best::ParticipantRegistry& registry,
                                                             const ExpressOptions& options) {
    kadoka::best::Participant participant = make_express_lemon_participant(options);
    registry.register_participant(participant);
    return participant;
}

/* {
  "責務": ["run_express_lemon_league: 個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する"],
  "引数": ["entrants: 個体と Engine", "options: 対局計画の方式と seed", "limits: 共通の対局上限", "opening: 全局共通の開始局面"],
  "戻り値": ["run: Registry の保存形式と対局ログ"],
  "副作用": ["Engine の search が呼ばれる"],
  "エラー": ["std::invalid_argument: 個体が 2 件未満、Engine が空、個体が不正"]
} */
ExpressLeagueRun run_express_lemon_league(const std::vector<ExpressLeagueEntrant>& entrants,
                                          const league::SchedulerOptions& options,
                                          const shogi::runtime::MatchLimits& limits, const shogi::Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("express lemon league needs at least two entrants");
    }
    kadoka::best::ParticipantRegistry registry;
    std::map<std::string, shogi::Engine*> engines;
    for (const ExpressLeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("express lemon league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);

    ExpressLeagueRun run;
    run.registry_text = kadoka::best::serialize_registry(registry);
    for (const league::MatchConfig& match : schedule) {
        const shogi::runtime::MatchResult played = shogi::runtime::run_headless_match(
            *engines.at(match.black.value), *engines.at(match.white.value), opening, limits);
        ExpressLeagueGameLog entry;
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

} // namespace kadoka::express_lemon
