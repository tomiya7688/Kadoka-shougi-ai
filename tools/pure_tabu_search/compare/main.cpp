// {
//   責務: [kadoka_pure_tabu_compare: ランダム非復元・tabuなし・tabuを同じ解表現・評価器・評価回数・seedで比べる（#542）],
//   依存: [kadoka_shogi_pure_tabu_search] [kadoka_shogi_runtime]
// }

#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/tabu/pure_tabu_engine.hpp"
#include "kadoka/tabu/strategy_engine.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <random>

using namespace kadoka::shogi;
using namespace kadoka::tabu;

namespace {

// {
//   責務: [sample_position: seed から決まる合法手を指した局面列を作る],
//   引数: [seed] [plies: 手数],
//   戻り値: [初期局面からの局面列]
// }
std::vector<Position> sample_position(std::uint64_t seed, int plies) {
    std::mt19937_64 engine(seed);
    std::vector<Position> history{Position::startpos()};
    for (int ply = 0; ply < plies; ++ply) {
        const auto legal = generate_legal_moves(history.back());
        if (legal.empty()) {
            break;
        }
        history.push_back(history.back().after_move(legal[engine() % legal.size()]));
    }
    return history;
}

} // namespace

// {
//   責務: [main: 局面の比較と、現行版を相手にした対局を表示する],
//   引数: [argv[1]: 局面数（既定20）] [argv[2]: 末端評価の上限（既定4000）] [argv[3]: 各modeの対局数（既定0）],
//   戻り値: [0。不正な引数は2]
// }
int main(int argc, char** argv) {
    const int positions = argc > 1 ? std::atoi(argv[1]) : 20;
    const auto budget = static_cast<std::size_t>(argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 4000);
    const int games = argc > 3 ? std::atoi(argv[3]) : 0;
    if (positions <= 0 || budget == 0 || games < 0) {
        std::cerr << "usage: kadoka_pure_tabu_compare [positions>0] [leaf_budget>0] [games>=0]\n";
        return 2;
    }
    const std::array<std::pair<StrategyMode, const char*>, 3> modes{{{StrategyMode::RandomSampling, "random"},
                                                                     {StrategyMode::LocalSearch, "no_tabu"},
                                                                     {StrategyMode::Tabu, "tabu"}}};
    for (const auto& [mode, label] : modes) {
        double regret = 0, improvement = 0, revisits = 0, iterations = 0, escapes = 0, strategies = 0;
        int optimal = 0, fallback = 0;
        for (int i = 0; i < positions; ++i) {
            StrategyConfig config;
            config.mode = mode;
            config.seed = static_cast<std::uint64_t>(i) + 1;
            config.max_leaf_evaluations = budget;
            const auto history = sample_position(config.seed, 8 + (i % 5) * 8);
            const auto outcome = search_strategy(history, config, true);
            if (outcome.exact_values.empty()) {
                continue;
            }
            const int best = *std::max_element(outcome.exact_values.begin(), outcome.exact_values.end());
            const int chosen = outcome.exact_values[outcome.stats.best_root.value_or(0)];
            regret += std::min(best - chosen, 3000); // 詰みの差は3000cpで打ち切る（暫定値 #542）
            optimal += chosen == best ? 1 : 0;
            fallback += outcome.stats.best_root ? 0 : 1;
            improvement += std::min(outcome.stats.best_value - outcome.stats.first_value, 3000);
            revisits += static_cast<double>(outcome.stats.revisits);
            iterations += static_cast<double>(outcome.stats.iterations);
            escapes += static_cast<double>(outcome.stats.escapes);
            strategies += static_cast<double>(outcome.stats.strategies);
        }
        std::cout << "positions mode=" << label << " budget=" << budget << " mean_regret_cp=" << regret / positions
                  << " optimal=" << optimal << "/" << positions << " fallback=" << fallback
                  << " mean_improvement_cp=" << improvement / positions
                  << " revisit_rate=" << (iterations == 0 ? 0 : revisits / iterations)
                  << " escapes_per_position=" << escapes / positions
                  << " strategies_per_position=" << strategies / positions << std::endl;

        int wins = 0, losses = 0, draws = 0;
        std::uint32_t illegal = 0;
        for (int game = 0; game < games; ++game) {
            const auto seed = static_cast<std::uint64_t>(game / 2) + 100;
            StrategyConfig config;
            config.mode = mode;
            config.seed = seed;
            StrategyTabuEngine challenger(config);
            PureTabuOptions options;
            options.seed = seed;
            PureTabuSearchEngine control(options);
            const bool black = game % 2 == 0;
            runtime::MatchLimits limits;
            limits.black_search.node_limit = budget;
            limits.white_search.node_limit = budget;
            limits.max_plies = 120; // 暫定値 #542
            Engine& first = black ? static_cast<Engine&>(challenger) : static_cast<Engine&>(control);
            Engine& second = black ? static_cast<Engine&>(control) : static_cast<Engine&>(challenger);
            const auto match = runtime::run_headless_match(first, second, sample_position(seed, 4).back(), limits);
            illegal += match.black_illegal_outputs + match.white_illegal_outputs;
            if (!match.outcome.winner) {
                ++draws;
            } else if ((*match.outcome.winner == Color::Black) == black) {
                ++wins;
            } else {
                ++losses;
            }
        }
        if (games > 0) {
            std::cout << "matches mode=" << label << " vs=pure_tabu_search games=" << games << " wins=" << wins
                      << " losses=" << losses << " draws=" << draws << " illegal_outputs=" << illegal << std::endl;
        }
    }
    return 0;
}
