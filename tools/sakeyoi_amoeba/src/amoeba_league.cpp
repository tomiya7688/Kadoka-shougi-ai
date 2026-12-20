#include "kadoka/amoeba/amoeba_league.hpp"

#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::amoeba {

namespace {

/*
{
  "責務": { "result_name": "対局結果を保存用の名前にする" },
  "引数": { "result": "対局結果" },
  "戻り値": { "name": "固定名" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "未知の値は unknown を返す" }
}
*/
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

/*
{
  "責務": { "side_result": "対局結果を、指定した側から見た SideResult に変換する" },
  "引数": {
    "result": "対局結果",
    "side": "見る側"
  },
  "戻り値": { "result": "勝ち・負け・引き分け・未決着のいずれか" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
SideResult side_result(shogi::runtime::GameResult result, shogi::Color side) {
    switch (result) {
    case shogi::runtime::GameResult::BlackWin:
        return side == shogi::Color::Black ? SideResult::Win : SideResult::Loss;
    case shogi::runtime::GameResult::WhiteWin:
        return side == shogi::Color::White ? SideResult::Win : SideResult::Loss;
    case shogi::runtime::GameResult::Draw:
        return SideResult::Draw;
    case shogi::runtime::GameResult::ReplayRequired:
    case shogi::runtime::GameResult::Unresolved:
        return SideResult::Unfinished;
    }
    return SideResult::Unfinished;
}

} // namespace

/*
{
  "責務": { "make_sakeyoi_amoeba_family": "公式版・Pure版・参照版の競技個体を作る" },
  "処理": [
    "公式版は既定の AmoebaOptions（sakeyoi_amoeba_v1）",
    "Pure 版は pure_population_options（pure_piece_population_maximizer_v1）",
    "参照版は pure_capture_growth_options（pure_capture_growth_search_v1）"
  ],
  "戻り値": { "participants": "公式版・Pure版・参照版の順の個体一覧" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
std::vector<best::Participant> make_sakeyoi_amoeba_family() {
    return {
        make_sakeyoi_amoeba_participant(AmoebaOptions{}),
        make_sakeyoi_amoeba_participant(pure_population_options()),
        make_sakeyoi_amoeba_participant(pure_capture_growth_options()),
    };
}

/*
{
  "責務": { "register_sakeyoi_amoeba_family": "公式版・Pure版・参照版を共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry" },
  "副作用": { "registry": "3個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
void register_sakeyoi_amoeba_family(best::ParticipantRegistry& registry) {
    for (const best::Participant& participant : make_sakeyoi_amoeba_family()) {
        registry.register_participant(participant);
    }
}

/*
{
  "責務": { "run_sakeyoi_amoeba_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局して失敗類型を集計する" },
  "処理": [
    "個体数と Engine を検証し、Registry へ登録する",
    "create_schedule で先後バランス済みの総当たりを作る",
    "各局を開始局面から run_headless_match で対局し、両側の記録を replay_side で作って telemetry と失敗類型を求める"
  ],
  "引数": {
    "entrants": "個体と Engine（2つ以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ごとの記録" },
  "副作用": { "Engine": "探索状態が変わる" },
  "エラー": { "std::invalid_argument": "個体が2未満、または Engine が null、または ID が重複" }
}
*/
AmoebaLeagueRun run_sakeyoi_amoeba_league(const std::vector<AmoebaLeagueEntrant>& entrants,
                                          const league::SchedulerOptions& options,
                                          const shogi::runtime::MatchLimits& limits, const shogi::Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("sakeyoi amoeba league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, shogi::Engine*> engines;
    for (const AmoebaLeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("sakeyoi amoeba league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);

    AmoebaLeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    for (const league::MatchConfig& match : schedule) {
        const shogi::runtime::MatchResult played = shogi::runtime::run_headless_match(
            *engines.at(match.black.value), *engines.at(match.white.value), opening, limits);

        AmoebaLeagueGame game;
        game.match_id = match.match_id;
        game.black_id = match.black.value;
        game.white_id = match.white.value;
        game.seed = match.seed;
        game.result = result_name(played.outcome.result);
        game.plies = played.accepted_moves.size();

        const SideResult black_result = side_result(played.outcome.result, shogi::Color::Black);
        const SideResult white_result = side_result(played.outcome.result, shogi::Color::White);
        const std::vector<MoveRecord> black_records = replay_side(opening, played.accepted_moves, shogi::Color::Black);
        const std::vector<MoveRecord> white_records = replay_side(opening, played.accepted_moves, shogi::Color::White);
        game.black = summarize_side(black_records, black_result);
        game.white = summarize_side(white_records, white_result);
        game.black_failures = judge_failures(black_records, black_result);
        game.white_failures = judge_failures(white_records, white_result);
        run.games.push_back(std::move(game));
    }
    return run;
}

} // namespace kadoka::amoeba
