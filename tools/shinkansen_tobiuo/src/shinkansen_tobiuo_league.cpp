#include "kadoka/tobiuo/shinkansen_tobiuo_league.hpp"

#include <map>
#include <sstream>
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

// {
//   責務: [outcome_for: 対局結果を指定の手番側の勝敗にする],
//   引数: [result: 対局結果] [black: 先手側なら true],
//   戻り値: [outcome: 勝ち・負け・引き分け。決着しない結果は引き分け扱い],
//   処理: [1: 勝者と手番を比べる]
// }
SelfOutcome outcome_for(shogi::runtime::GameResult result, bool black) {
    if (result == shogi::runtime::GameResult::BlackWin) {
        return black ? SelfOutcome::Win : SelfOutcome::Loss;
    }
    if (result == shogi::runtime::GameResult::WhiteWin) {
        return black ? SelfOutcome::Loss : SelfOutcome::Win;
    }
    return SelfOutcome::Draw;
}

// {
//   責務: [append_rows: 1 局の片側の時系列を TSV の行として追加する],
//   引数: [out: 出力先] [match_id: 対局 ID] [side: 先後の名前] [participant: 個体 ID] [think: 消費] [trace: 判断の記録],
//   戻り値: [なし],
//   処理: [1: 手番順に消費と記録を 1 行にする。記録が無い列は - にする],
//   副作用: [out へ書き足す]
// }
void append_rows(std::ostringstream& out, const std::string& match_id, const char* side, const std::string& participant,
                 const std::vector<ThinkSample>& think, const std::vector<MoveTrace>& trace) {
    for (std::size_t i = 0; i < think.size(); ++i) {
        out << match_id << '\t' << side << '\t' << participant << '\t' << i << '\t' << think[i].nodes << '\t'
            << think[i].micros << '\t' << think[i].depth << '\t' << (think[i].timed_out ? 1 : 0) << '\t';
        if (i < trace.size()) {
            out << trace[i].bank_balance << '\t' << trace[i].complexity << '\t' << trace[i].expected_width << '\t'
                << (trace[i].critical ? 1 : 0) << '\t' << trace[i].bank_withdrawn << '\n';
        } else {
            out << "-\t-\t-\t-\t-\n";
        }
    }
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
        shogi::Engine* black = engines.at(match.black.value);
        shogi::Engine* white = engines.at(match.white.value);
        auto* black_tobiuo = dynamic_cast<ShinkansenTobiuoEngine*>(black);
        auto* white_tobiuo = dynamic_cast<ShinkansenTobiuoEngine*>(white);
        if (black_tobiuo != nullptr) {
            black_tobiuo->new_game();
        }
        if (white_tobiuo != nullptr) {
            white_tobiuo->new_game();
        }
        RecordingEngine black_recorder(*black);
        RecordingEngine white_recorder(*white);
        const shogi::runtime::MatchResult played =
            shogi::runtime::run_headless_match(black_recorder, white_recorder, opening, limits);
        LeagueGameLog entry;
        entry.match_id = match.match_id;
        entry.black_id = match.black.value;
        entry.white_id = match.white.value;
        entry.seed = match.seed;
        entry.result = result_name(played.outcome.result);
        entry.plies = played.accepted_moves.size();
        entry.black_illegal = played.black_illegal_outputs;
        entry.white_illegal = played.white_illegal_outputs;
        entry.black_think = black_recorder.samples();
        entry.white_think = white_recorder.samples();
        if (black_tobiuo != nullptr) {
            entry.black_trace = black_tobiuo->trace();
            entry.black_failures =
                classify_tobiuo_failures(entry.black_trace, outcome_for(played.outcome.result, true));
        }
        if (white_tobiuo != nullptr) {
            entry.white_trace = white_tobiuo->trace();
            entry.white_failures =
                classify_tobiuo_failures(entry.white_trace, outcome_for(played.outcome.result, false));
        }
        run.games.push_back(std::move(entry));
    }
    return run;
}

// {
//   責務: [tobiuo_timeline_tsv: 対局の時系列を TSV にする],
//   処理: [1: 見出しを書く] [2: 各局の先手と後手の行を書く],
//   引数: [run: 対局の結果],
//   戻り値: [tsv: タブ区切りの文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string tobiuo_timeline_tsv(const LeagueRun& run) {
    std::ostringstream out;
    out << "match_id\tside\tparticipant\tturn\tnodes\tmicros\tdepth\ttimeout\tbank\tcomplexity\twidth\tcritical\t"
           "withdrawn\n";
    for (const LeagueGameLog& game : run.games) {
        append_rows(out, game.match_id, "black", game.black_id, game.black_think, game.black_trace);
        append_rows(out, game.match_id, "white", game.white_id, game.white_think, game.white_trace);
    }
    return out.str();
}

} // namespace kadoka::tobiuo
