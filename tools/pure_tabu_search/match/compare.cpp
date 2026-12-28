// {
//   責務: [kadoka_pure_tabu_compare: 同じ評価器・ノード予算・seedで、無作為非復元・tabuなし・構造的近傍tabuの指標と棋力を比べる],
//   依存: [kadoka_shogi_pure_tabu_search] [kadoka_shogi_runtime]
// }

#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/tabu/strategy_engine.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <random>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;
using namespace kadoka::tabu;

namespace {

// {
//   責務: [opening: seedから4手進めた開始局面を作る],
//   引数: [seed: 乱数seed],
//   戻り値: [局面],
//   処理: [1: 合法手から順に選んで進める]
// }
Position opening(std::uint64_t seed) {
    std::mt19937_64 engine(seed);
    Position position = Position::startpos();
    for (int ply = 0; ply < 4; ++ply) {
        const auto legal = generate_legal_moves(position);
        position = position.after_move(legal[engine() % legal.size()]);
    }
    return position;
}

// {
//   責務: [make_engine: 方式とseedから戦略探索器を作る],
//   引数: [mode: 方式] [seed: seed],
//   戻り値: [探索器],
//   処理: [1: 既定設定の方式とseedだけを変える]
// }
PureTabuStrategyEngine make_engine(StrategyMode mode, std::uint64_t seed) {
    PureTabuStrategyOptions options;
    options.search.mode = mode;
    options.search.seed = seed;
    return PureTabuStrategyEngine(options);
}

constexpr const char* kNames[] = {"tabu", "no_tabu", "random"};

} // namespace

// {
//   責務: [main: 局面ごとの指標と、tabu対他方式の対局結果を表示する],
//   引数: [positions: 指標の局面数（引数1、既定20）] [node_limit: ノード上限（引数2、既定5000）]
//   [games: 相手ごとの対局数（引数3、既定0）] [max_plies: 手数上限（引数4、既定100）],
//   戻り値: [正常終了0、不正な引数2、非合法出力があれば1],
//   処理: [1: 各局面で3方式を実行して集計する] [2: 全葉を評価した深さ3の正解と比べる] [3: 対局する]
// }
int main(int argc, char** argv) {
    const int positions = argc > 1 ? std::atoi(argv[1]) : 20;
    const auto node_limit = static_cast<std::uint64_t>(argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 5000);
    const int games = argc > 3 ? std::atoi(argv[3]) : 0;
    const auto max_plies = static_cast<std::uint32_t>(argc > 4 ? std::strtoul(argv[4], nullptr, 10) : 100);
    if (positions <= 0 || node_limit == 0 || games < 0 || max_plies == 0) {
        std::cerr << "usage: kadoka_pure_tabu_compare [positions>0] [node_limit>0] [games>=0] [max_plies>0]\n";
        return 2;
    }

    std::cout << std::unitbuf;
    double value[3]{}, gain[3]{}, revisit[3]{}, escapes[3]{}, optimal[3]{};
    int covered[3]{};
    for (int i = 0; i < positions; ++i) {
        const auto seed = static_cast<std::uint64_t>(i + 1);
        const Position position = opening(seed);
        // 正解: 予算を実質無制限にした無作為非復元で全葉を評価した深さ3の保証値
        PureTabuStrategyOptions full;
        full.search.mode = StrategyMode::RandomWithoutReplacement;
        full.search.max_iterations = 100000000;
        SearchLimits unlimited;
        unlimited.node_limit = 100000000;
        PureTabuStrategyEngine exact(full);
        const int best = exact.search(position, unlimited).score_cp;
        for (int mode = 0; mode < 3; ++mode) {
            auto engine = make_engine(static_cast<StrategyMode>(mode), seed);
            SearchLimits limits;
            limits.node_limit = node_limit;
            (void)engine.search(position, limits);
            const StrategyResult& m = engine.last_metrics();
            if (!m.best_root) {
                continue;
            }
            ++covered[mode];
            value[mode] += m.best_value;
            gain[mode] += m.best_value - m.first_value;
            revisit[mode] +=
                m.iterations == 0 ? 0.0 : static_cast<double>(m.revisits) / static_cast<double>(m.iterations);
            escapes[mode] += static_cast<double>(m.escapes);
            optimal[mode] += m.best_value >= best ? 1.0 : 0.0;
        }
    }
    for (int mode = 0; mode < 3; ++mode) {
        const double n = covered[mode] == 0 ? 1.0 : covered[mode];
        std::cout << "metrics mode=" << kNames[mode] << " positions=" << positions << " covered=" << covered[mode]
                  << " mean_value=" << value[mode] / n << " mean_gain=" << gain[mode] / n
                  << " revisit_rate=" << revisit[mode] / n << " mean_escapes=" << escapes[mode] / n
                  << " reached_exact=" << optimal[mode] / n << "\n";
    }

    std::uint32_t illegal = 0;
    for (int opponent = 1; opponent < 3 && games > 0; ++opponent) {
        int wins = 0, losses = 0, draws = 0;
        for (int game = 0; game < games; ++game) {
            const auto seed = static_cast<std::uint64_t>(100 + game / 2);
            auto tabu = make_engine(StrategyMode::StructuredTabu, seed);
            auto other = make_engine(static_cast<StrategyMode>(opponent), seed);
            const bool tabu_black = game % 2 == 0;
            MatchLimits limits;
            limits.black_search.node_limit = node_limit;
            limits.white_search.node_limit = node_limit;
            limits.max_plies = max_plies;
            const MatchResult match =
                run_headless_match(tabu_black ? tabu : other, tabu_black ? other : tabu, opening(seed), limits);
            illegal += match.black_illegal_outputs + match.white_illegal_outputs;
            if (!match.outcome.winner) {
                ++draws;
            } else if ((*match.outcome.winner == Color::Black) == tabu_black) {
                ++wins;
            } else {
                ++losses;
            }
        }
        std::cout << "match tabu_vs=" << kNames[opponent] << " games=" << games << " wins=" << wins
                  << " losses=" << losses << " draws=" << draws << " illegal_outputs=" << illegal << "\n";
    }
    return illegal == 0 ? 0 : 1;
}
