// {
//   責務: [kadoka_pure_tabu_compare: 同じ評価器・seed・評価回数または時間の条件で根手の選び方を比べる（#542）],
//   依存: [kadoka_shogi_pure_tabu_search]
// }

#include "kadoka/movegen.hpp"
#include "kadoka/tabu/pure_tabu_engine.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::tabu;

namespace {

/* {
  "責務": "Method: 比べる方法1つ",
  "フィールド": ["name: 表示名", "method: 選び方", "tenure: tabu の反復数"]
} */
struct Method {
    const char* name;
    SearchMethod method;
    std::size_t tenure;
};

/* {
  "責務": "sample_position: seedから合法手をランダムに指した局面列を作る",
  "引数": ["seed: 乱数seed"],
  "戻り値": "初期局面からの局面列（8から23手）",
  "処理": ["合法手が無くなる手は指さずに止める"]
} */
std::vector<Position> sample_position(std::uint64_t seed) {
    std::mt19937_64 engine(seed);
    std::vector<Position> history{Position::startpos()};
    const auto plies = 8 + seed % 16;
    for (std::uint64_t ply = 0; ply < plies; ++ply) {
        const auto legal = generate_legal_moves(history.back());
        const Position next = history.back().after_move(legal[engine() % legal.size()]);
        if (generate_legal_moves(next).empty()) {
            break;
        }
        history.push_back(next);
    }
    return history;
}

} // namespace

/* {
  "責務": "main: 局面ごとの全根手評価を基準に、方法ごとの損失・最善到達率・再訪率・脱出数を表示する",
  "引数": ["positions: 局面数（引数1、既定100）"],
  "戻り値": "正常終了時0",
  "処理": [
    "1: 全根手を評価して基準の最善値を得る",
    "2: 評価回数4・8・16と時間20ms・80msの条件で各方法を走らせる",
    "4: 1回の探索の所要時間の平均と最大を表示し、時間上限の超過を確かめる",
    "3: 再訪率は反復のうち選択済みの候補を選んだ割合、脱出は評価値が下がる移動の後に大域最良が更新された回数"
  ]
}
*/
int main(int argc, char** argv) {
    const auto positions = static_cast<std::uint64_t>(argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 100);
    const Method methods[] = {{"index", SearchMethod::IndexTabu, 5},
                              {"index-notabu", SearchMethod::IndexTabu, 0},
                              {"structured", SearchMethod::StructuredTabu, 5},
                              {"structured-notabu", SearchMethod::StructuredTabu, 0},
                              {"random", SearchMethod::Random, 0}};
    struct Condition {
        std::size_t evaluations;
        int time_ms;
    };
    for (const Condition condition : {Condition{4, 0}, {8, 0}, {16, 0}, {0, 20}, {0, 80}}) {
        for (const Method& method : methods) {
            double regret = 0;
            double hits = 0;
            double iterations = 0;
            double revisits = 0;
            double escapes = 0;
            double evaluations = 0;
            double restarts = 0;
            double runs = 0;
            double elapsed_total = 0;
            double elapsed_max = 0;
            for (std::uint64_t seed = 1; seed <= positions; ++seed) {
                const auto history = sample_position(seed);
                SearchLimits limits;
                limits.node_limit = 100000000ULL; // 比較用の実質無制限 #542
                PureTabuOptions full;
                full.method = SearchMethod::Random;
                const auto all = PureTabuSearchEngine(full).analyze(history.back(), limits, history);
                if (!all.tabu.best_index) {
                    continue;
                }
                PureTabuOptions options;
                options.seed = seed;
                options.method = method.method;
                options.tenure = method.tenure;
                options.max_evaluations = condition.evaluations;
                if (condition.time_ms > 0) {
                    limits.time_limit = std::chrono::milliseconds(condition.time_ms);
                }
                const auto started = std::chrono::steady_clock::now();
                const auto run = PureTabuSearchEngine(options).analyze(history.back(), limits, history);
                const double elapsed =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
                elapsed_total += elapsed;
                elapsed_max = std::max(elapsed_max, elapsed);
                // 評価が無い時は合法fallback（先頭の手）の真の値で損失を数える
                const std::size_t chosen = run.tabu.best_index.value_or(0);
                const int loss = all.tabu.best_score - all.root_scores[chosen].value();
                regret += loss;
                hits += loss == 0 ? 1 : 0;
                std::set<std::size_t> seen;
                bool descended = false;
                for (std::size_t i = 0; i < run.tabu.trace.size(); ++i) {
                    revisits += seen.insert(run.tabu.trace[i]).second ? 0 : 1;
                    if (i > 0) {
                        descended = descended || run.tabu.trace_scores[i] < run.tabu.trace_scores[i - 1];
                        if (descended && run.tabu.best_history[i] > run.tabu.best_history[i - 1]) {
                            ++escapes;
                            descended = false;
                        }
                    }
                }
                iterations += static_cast<double>(run.tabu.iterations);
                evaluations += static_cast<double>(run.tabu.evaluations);
                restarts += static_cast<double>(run.tabu.restarts);
                ++runs;
            }
            std::cout << "evals=" << condition.evaluations << " time_ms=" << condition.time_ms
                      << " method=" << method.name << " positions=" << runs << " mean_regret_cp=" << regret / runs
                      << " optimum_rate=" << hits / runs
                      << " revisit_rate=" << (iterations > 0 ? revisits / iterations : 0.0)
                      << " escapes=" << escapes / runs << " restarts=" << restarts / runs
                      << " evaluations=" << evaluations / runs << " mean_ms=" << elapsed_total / runs
                      << " max_ms=" << elapsed_max << std::endl;
        }
    }
    return 0;
}
