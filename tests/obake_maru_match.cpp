#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/obake_maru/maru_engine.hpp"
#include "kadoka/obake_maru/maru_random.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_maru;

namespace {

// {
//   責務: [MatchStats: まるの対局結果を勝ち・負け・引き分け・停止に分けて集計する],
//   フィールド: {
//     "games": "対局数",
//     "maru_wins": "まるの勝ち（相手に合法手が無い）",
//     "maru_losses": "まるの負け（まるに合法手が無い）",
//     "draws": "最大手数に達した対局",
//     "stopped": "まるが試行上限で止まった対局（勝敗に数えない。依存: #84・#85）",
//     "stopped_in_check": "停止のうち、まるが王手を受けていた対局",
//     "maru_wins_black": "まるが先手の時の勝ち",
//     "maru_wins_white": "まるが後手の時の勝ち"
//   }
// }
struct MatchStats {
    std::uint64_t games = 0;
    std::uint64_t maru_wins = 0;
    std::uint64_t maru_losses = 0;
    std::uint64_t draws = 0;
    std::uint64_t stopped = 0;
    std::uint64_t stopped_in_check = 0;
    std::uint64_t maru_wins_black = 0;
    std::uint64_t maru_wins_white = 0;
};

// {
//   責務: [play_match: まると相手（seed 由来の合法手ランダム）を対局させ、結果を集計する],
//   処理: [
//     1: seed 偶数はまるを先手、奇数は後手にして先後を入れ替える
//     2: まるの手は run_maru_turn で提案する。試行上限で止まった対局は停止として別に数える
//     3: 相手に合法手が無ければまるの勝ち、まるに合法手が無ければまるの負け、最大手数で引き分け
//   ],
//   引数: [games: 対局数] [max_plies: 1 対局の最大手数] [stats: 集計先]
//   戻り値: []
//   補足: [相手の差し替え口は opponent の選び方。#216 のかどかが実装されたら、ここへ接続する]
// }
void play_match(std::uint64_t games, std::uint32_t max_plies, MatchStats& stats) {
    for (std::uint64_t seed = 1; seed <= games; ++seed) {
        const Color maru_side = (seed % 2 == 0) ? Color::Black : Color::White;
        MaruConfig config;
        config.seed = seed;
        MaruEngine engine(config);
        MaruRandom opponent(seed * 7 + 1);
        Position position = Position::startpos();
        ++stats.games;
        bool finished = false;
        for (std::uint32_t ply = 0; ply < max_plies && !finished; ++ply) {
            if (position.side_to_move() == maru_side) {
                const bool in_check = is_in_check(position, maru_side);
                const MaruTurnOutcome outcome = run_maru_turn(engine, position, SearchLimits{}, "match");
                if (outcome.status == MaruTurnStatus::Applied) {
                    position = *outcome.next_position;
                    continue;
                }
                if (outcome.status == MaruTurnStatus::RetryLimitReached) {
                    ++stats.stopped;
                    if (in_check) {
                        ++stats.stopped_in_check;
                    }
                } else {
                    ++stats.maru_losses;
                }
                finished = true;
                break;
            }
            // 相手は合法手からランダムに指す（固定 seed）
            const std::vector<Move> legal = generate_legal_moves(position);
            if (legal.empty()) {
                ++stats.maru_wins;
                if (maru_side == Color::Black) {
                    ++stats.maru_wins_black;
                } else {
                    ++stats.maru_wins_white;
                }
                finished = true;
                break;
            }
            position = position.after_move(legal[opponent.next_below(static_cast<std::uint32_t>(legal.size()))]);
        }
        if (!finished) {
            ++stats.draws;
        }
    }
}

} // namespace

// {
//   責務: [main: 固定条件でまるの対局を実行し、勝ち越しの材料を表示する],
//   処理: [1: 引数（対局数・最大手数）を読む 2: play_match を実行する 3: 集計を表示する],
//   引数: [argv: 対局数（既定 200）、最大手数（既定 120）]
//   戻り値: [0: 実行できた。合否は勝敗では決めない（#216 の対局は依存）]
// }
int main(int argc, char** argv) {
    const std::uint64_t games = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 200;
    const std::uint32_t max_plies = argc > 2 ? static_cast<std::uint32_t>(std::strtoul(argv[2], nullptr, 10)) : 120;
    MatchStats stats;
    play_match(games, max_plies, stats);
    std::cout << "games=" << stats.games << " max_plies=" << max_plies << "\n";
    std::cout << "maru_wins=" << stats.maru_wins << " maru_losses=" << stats.maru_losses << " draws=" << stats.draws
              << " net_wins="
              << static_cast<std::int64_t>(stats.maru_wins) - static_cast<std::int64_t>(stats.maru_losses) << "\n";
    std::cout << "stopped=" << stats.stopped << " stopped_in_check=" << stats.stopped_in_check
              << " (not counted as win or loss; depends on #84, #85)\n";
    std::cout << "maru_wins_black=" << stats.maru_wins_black << " maru_wins_white=" << stats.maru_wins_white << "\n";
    return 0;
}
