// {
//   責務: [tatsumaki_ab: たつまき（親和度あり）と generic 基準（親和度なし）の A/B 対局を、開始局面を変えて実行し集計する（Issue #337）],
//   引数: [openings: 開始局面の数（既定 10）] [random_plies: 開始局面を作る無作為の手数（既定 6）] [node_limit: 両者の 1 手の探索ノード上限（既定 2000）] [seed: 開始局面の乱数 seed（既定 1）],
//   出力: [標準出力: 対局数・たつまきの勝敗（先後別）・引き分け・未決着]
// }

#include "kadoka/movegen.hpp"
#include "kadoka/tatsumaki/detail_report.hpp"
#include "kadoka/tatsumaki/tatsumaki_engine.hpp"
#include "kadoka/tatsumaki/tatsumaki_league.hpp"
#include "kadoka/terminal.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::tatsumaki;

namespace {

// {
//   責務: [parse_arg: 引数を整数として読む（無ければ既定値）],
//   引数: [argc: 引数の数] [argv: 引数] [index: 添字] [fallback: 既定値]
//   戻り値: [value: 読んだ値]
// }
std::uint64_t parse_arg(int argc, char** argv, int index, std::uint64_t fallback) {
    return index < argc ? std::stoull(argv[index]) : fallback;
}

// {
//   責務: [random_opening: 平手から無作為に指した局面を作る（終局したら止める）],
//   引数: [random_plies: 指す手数の上限] [rng: 乱数源]
//   戻り値: [position: 開始局面]
// }
Position random_opening(std::uint64_t random_plies, std::mt19937_64& rng) {
    Position position = Position::startpos();
    for (std::uint64_t ply = 0; ply < random_plies; ++ply) {
        if (adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing) {
            break;
        }
        const std::vector<Move> legal = generate_legal_moves(position);
        if (legal.empty()) {
            break;
        }
        position = position.after_move(legal[rng() % legal.size()]);
    }
    return position;
}

} // namespace

int main(int argc, char** argv) {
    const std::uint64_t openings = parse_arg(argc, argv, 1, 10);     // #337 計測の既定値
    const std::uint64_t random_plies = parse_arg(argc, argv, 2, 6);  // #337 計測の既定値
    const std::uint64_t node_limit = parse_arg(argc, argv, 3, 2000); // #337 計測の既定値
    const std::uint64_t seed = parse_arg(argc, argv, 4, 1);

    TatsumakiConfig territory_config;
    TatsumakiConfig generic_config;
    generic_config.territory_enabled = false;
    TatsumakiEngine territory_engine(territory_config);
    TatsumakiEngine generic_engine(generic_config);
    const std::vector<LeagueEntrant> entrants{{make_tatsumaki_participant(territory_config), &territory_engine},
                                              {make_tatsumaki_participant(generic_config), &generic_engine}};
    const std::string tatsumaki_id = entrants.front().participant.id.value;

    runtime::MatchLimits limits;
    limits.black_search.node_limit = node_limit;
    limits.white_search.node_limit = node_limit;
    limits.max_plies = 200;

    std::mt19937_64 rng(seed);
    std::uint64_t games = 0;
    std::uint64_t wins = 0;
    std::uint64_t losses = 0;
    std::uint64_t draws = 0;
    std::uint64_t other = 0;
    std::uint64_t wins_black = 0;
    std::uint64_t wins_white = 0;
    // 結果名ごとの件数（未決着の内訳を隠さないため）
    std::map<std::string, std::uint64_t> result_counts;
    std::vector<LeagueGameLog> logs;
    for (std::uint64_t index = 0; index < openings; ++index) {
        const Position opening = random_opening(random_plies, rng);
        const LeagueRun run = run_tatsumaki_league(entrants, kadoka::league::SchedulerOptions{}, limits, opening);
        // 進捗を1開始局面ごとに出す（長い計測が途中で止まっても結果を確かめられるように）
        std::cout << "opening " << index + 1 << "/" << openings << " done" << std::endl;
        logs.insert(logs.end(), run.games.begin(), run.games.end());
        for (const LeagueGameLog& game : run.games) {
            ++games;
            ++result_counts[game.result];
            const bool tatsumaki_black = game.black_id == tatsumaki_id;
            const std::string tatsumaki_win = tatsumaki_black ? "black_win" : "white_win";
            const std::string generic_win = tatsumaki_black ? "white_win" : "black_win";
            if (game.result == tatsumaki_win) {
                ++wins;
                tatsumaki_black ? ++wins_black : ++wins_white;
            } else if (game.result == generic_win) {
                ++losses;
            } else if (game.result == "draw") {
                ++draws;
            } else {
                ++other;
            }
        }
    }
    std::cout << "games=" << games << " tatsumaki_wins=" << wins << " tatsumaki_losses=" << losses << " draws=" << draws
              << " other=" << other << " wins_as_black=" << wins_black << " wins_as_white=" << wins_white << "\n";
    for (const auto& [name, count] : result_counts) {
        std::cout << "result " << name << "=" << count << "\n";
    }
    // 専門領域と領域外の成績を分けた詳細指標（#323 へ渡す形式）
    std::cout << "detail "
              << to_json(summarize_games(logs, tatsumaki_id, territory_config.model, territory_config.thresholds))
              << "\n";
    return 0;
}
