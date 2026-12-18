#include "kadoka/episodic/shogi_ab.hpp"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

// {
//   責務: [main: 既定の条件（または引数の局数・ノード上限）で同一計算量の A/B 検査を実行し、結果を表示する],
//   処理: [
//     1: 引数（train, test, node_limit）があれば上書きする,
//     2: run_shogi_ab を実行する,
//     3: 勝敗・得点率・区間・ノード数・記憶の使用を表示する
//   ],
//   引数: [argc: 引数の数] [argv: train_games test_games node_limit の順（省略可）],
//   戻り値: [成功なら0、設定不正なら1]
// }
int main(int argc, char** argv) {
    using kadoka::episodic::shogi::AbConfig;
    AbConfig config;
    try {
        if (argc > 1)
            config.train_games = std::stoul(argv[1]);
        if (argc > 2)
            config.test_games = std::stoul(argv[2]);
        if (argc > 3)
            config.node_limit = std::stoll(argv[3]);
        const auto report = kadoka::episodic::shogi::run_shogi_ab(config);
        std::cout << "memory_entries=" << report.memory_entries << " merged=" << report.merged << '\n';
        std::cout << "games=" << report.games << " memory_wins=" << report.memory_wins
                  << " base_wins=" << report.base_wins << " draws=" << report.draws << '\n';
        std::cout << "memory_score=" << report.memory_score << " wilson95=[" << report.score_low << ", "
                  << report.score_high << "]\n";
        std::cout << "memory_nodes=" << report.memory_nodes << " base_nodes=" << report.base_nodes
                  << " memory_moves=" << report.memory_moves << " base_moves=" << report.base_moves << '\n';
        std::cout << "memory_decisions=" << report.memory_decisions << " games_with_memory=" << report.games_with_memory
                  << " losses_with_memory=" << report.losses_with_memory << '\n';
    } catch (const std::exception& error) {
        std::cerr << "kadoka_episodic_ab failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
