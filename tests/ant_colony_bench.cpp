#include "kadoka/ant_colony/genome.hpp"
#include "kadoka/ant_colony/move_selector.hpp"
#include "kadoka/position.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>

using namespace kadoka::ant_colony;

// 責務: 平手局面で、アリ数と tick 数を変えたときの1手あたりの時間を計測して表示する
// 処理: [引数を読む, 同じ条件で select_move を数回回す, 1手あたりの平均ミリ秒と tick/秒を表示する]
// 引数: 省略可能な ants と ticks。省略時は 64 と 300
// 戻り値: 0（判定には使わない計測）
// 補足: 計測値は実行環境に依存する。仮の値の決定や合否には使わない (#324)
int main(int argc, char** argv) {
    const std::size_t ants = argc > 1 ? static_cast<std::size_t>(std::atoi(argv[1])) : 64;
    const std::size_t ticks = argc > 2 ? static_cast<std::size_t>(std::atoi(argv[2])) : 300;
    const int repeats = 5;

    Genome genome = default_genome();
    genome.values[gene::kAntCount] = static_cast<double>(ants);
    SelectionBudget budget;
    budget.max_ticks = ticks;
    budget.allow_early_stop = false;
    budget.count_window = 20;

    const kadoka::shogi::Position start = kadoka::shogi::Position::startpos();
    const auto began = std::chrono::steady_clock::now();
    for (int i = 0; i < repeats; ++i) {
        budget.seed = static_cast<std::uint64_t>(i + 1);
        (void)select_move(start, genome, budget, 0);
    }
    const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - began;
    const double per_move_ms = elapsed.count() / repeats;
    const double ticks_per_second = static_cast<double>(ticks) / (per_move_ms / 1000.0);
    std::printf("ants=%zu ticks=%zu per_move_ms=%.3f ticks_per_second=%.0f\n", ants, ticks, per_move_ms,
                ticks_per_second);
    return 0;
}
