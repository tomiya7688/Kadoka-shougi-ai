// {
//   "責務": "kadoka_tsumeru_match: つめるやつの固定seed対局を実行し、局ごとの結果と合計を表示する"
// }

#include "kadoka/tsumeru/evaluation.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>

// {
//   "責務": "main: 引数の固定条件で対局して表示する",
//   "引数": {"argv": "games seed node_limit max_plies（すべて省略可）"},
//   "戻り値": {"code": "正常0、不正な引数2"}
// }
int main(int argc, char** argv) {
    kadoka::tsumeru::EvaluationConfig config;
    if (argc > 1) {
        config.games = std::atoi(argv[1]);
    }
    if (argc > 2) {
        config.seed = std::strtoull(argv[2], nullptr, 10);
    }
    if (argc > 3) {
        config.node_limit = std::strtoull(argv[3], nullptr, 10);
    }
    if (argc > 4) {
        config.max_plies = static_cast<std::uint32_t>(std::strtoul(argv[4], nullptr, 10));
    }
    try {
        int wins = 0;
        int losses = 0;
        int others = 0;
        for (const auto& game : kadoka::tsumeru::run_evaluation(config)) {
            (game.score > 0 ? wins : game.score < 0 ? losses : others) += 1;
            std::cout << "seed=" << game.seed << " tsumeru=" << (game.tsumeru_black ? "black" : "white")
                      << " score=" << game.score << " checkmate=" << game.checkmate << " plies=" << game.plies
                      << " illegal=" << game.illegal_outputs << " moves=" << game.moves << '\n';
        }
        std::cout << "wins=" << wins << " losses=" << losses << " others=" << others << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
    return 0;
}
