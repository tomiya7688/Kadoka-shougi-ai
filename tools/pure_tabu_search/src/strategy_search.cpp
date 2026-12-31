#include "kadoka/tabu/strategy_search.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <map>
#include <random>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::tabu {

namespace {

// { 責務: [Strategy: 解。根手と応手ごとの返し手の番号], フィールド: [root: 根手] [answers: 応手順の返し手] }
struct Strategy {
    std::size_t root = 0;
    std::vector<std::size_t> answers{};
};

// { 責務: [Score: 戦略の良さ], フィールド: [value: 全応手の最小値] [ties: 最小値を取る応手の数] [worst: 最小値の応手の一つ] }
struct Score {
    int value = 0;
    std::size_t ties = 0;
    std::size_t worst = 0;
};

// {
//   責務: [better: 戦略の良さを比べる（最小値が大きい、同じなら最小値の応手が少ない方が良い）],
//   引数: [lhs: 比較元] [rhs: 比較先],
//   戻り値: [lhs が良ければ true]
// }
bool better(const Score& lhs, const Score& rhs) {
    return lhs.value != rhs.value ? lhs.value > rhs.value : lhs.ties < rhs.ties;
}

// { 責務: [Tabu: 禁止属性。根手の移動は reply と answer を使わない], フィールド: [is_root: 根手の属性か] [root] [reply] [answer] }
using Attribute = std::array<std::size_t, 4>;

// {
//   責務: [Evaluator: 末端値を記録しながら戦略を評価する],
//   フィールド: [problem: 対象] [config: 予算] [cache: 評価済み末端] [result: 計測値と最良の更新先]
// }
struct Evaluator {
    const StrategyProblem& problem;
    const StrategyConfig& config;
    StrategyResult& result;
    std::map<std::array<std::size_t, 3>, int> cache{};

    // {
    //   責務: [evaluate: 全応手を評価して戦略の良さを返し、大域最良を更新する],
    //   引数: [strategy: 評価する戦略],
    //   戻り値: [全応手を評価できればその良さ。予算切れなら nullopt],
    //   副作用: [cache と result を更新する]
    // }
    std::optional<Score> evaluate(const Strategy& strategy) {
        Score score;
        for (std::size_t reply = 0; reply < strategy.answers.size(); ++reply) {
            const std::array<std::size_t, 3> key{strategy.root, reply, strategy.answers[reply]};
            auto found = cache.find(key);
            if (found == cache.end()) {
                if (result.leaf_evaluations >= config.max_leaf_evaluations || (config.time_up && config.time_up())) {
                    result.budget_exhausted = true;
                    return std::nullopt;
                }
                const auto value = problem.leaf(key[0], key[1], key[2]);
                if (!value) {
                    result.budget_exhausted = true;
                    return std::nullopt;
                }
                ++result.leaf_evaluations;
                found = cache.emplace(key, *value).first;
            }
            if (score.ties == 0 || found->second < score.value) {
                score = {found->second, 1, reply};
            } else if (found->second == score.value) {
                ++score.ties;
            }
        }
        if (result.strategies == 0) {
            result.first_value = score.value;
        }
        ++result.strategies;
        if (!result.best_root || score.value > result.best_value) {
            result.best_root = strategy.root;
            result.best_value = score.value;
        }
        return score;
    }
};

// {
//   責務: [initial_strategy: seed と根手から決まる返し手で戦略を作る],
//   引数: [problem: 対象] [root: 根手] [seed: 乱数seed],
//   戻り値: [戦略]
// }
Strategy initial_strategy(const StrategyProblem& problem, std::size_t root, std::uint64_t seed) {
    std::mt19937_64 engine(seed ^ (static_cast<std::uint64_t>(root) * 0x9E3779B97F4A7C15ULL));
    Strategy strategy{root, std::vector<std::size_t>(problem.reply_count(root))};
    for (std::size_t reply = 0; reply < strategy.answers.size(); ++reply) {
        strategy.answers[reply] = static_cast<std::size_t>(engine() % problem.answer_count(root, reply));
    }
    return strategy;
}

// {
//   責務: [key_of: 戦略を重複判定の列にする],
//   引数: [strategy: 戦略],
//   戻り値: [根手と返し手の列]
// }
std::vector<std::size_t> key_of(const Strategy& strategy) {
    std::vector<std::size_t> key{strategy.root};
    key.insert(key.end(), strategy.answers.begin(), strategy.answers.end());
    return key;
}

// {
//   責務: [run_random: 根手と返し手を一様に抽出し、重複は評価せず捨てる対照探索],
//   引数: [problem: 対象] [config: 設定] [evaluator: 評価の記録],
//   戻り値: [なし],
//   副作用: [evaluator.result を更新する]
// }
void run_random(const StrategyProblem& problem, const StrategyConfig& config, Evaluator& evaluator) {
    std::mt19937_64 engine(config.seed);
    std::set<std::vector<std::size_t>> seen;
    StrategyResult& result = evaluator.result;
    while (result.iterations < config.max_iterations && !result.budget_exhausted) {
        ++result.iterations;
        const auto root = static_cast<std::size_t>(engine() % problem.root_count);
        Strategy strategy = initial_strategy(problem, root, engine());
        if (!seen.insert(key_of(strategy)).second) {
            ++result.revisits;
            continue;
        }
        (void)evaluator.evaluate(strategy);
    }
}

} // namespace

// {
//   責務: [run_strategy_search: 戦略を探索し、最悪値が最大の根手を返す],
//   処理: [1: 設定を検査する] [2: 抽出の対照なら run_random] [3: 近傍を作り、tabuでない最良の近傍へ移る]
//   [4: 停滞したら訪問の少ない根手へ移る],
//   引数: [problem: 対象] [config: 設定],
//   戻り値: [結果と計測値],
//   副作用: [problem.leaf を呼ぶ],
//   エラー: [answer_neighbors が0、または関数が空なら invalid_argument]
// }
StrategyResult run_strategy_search(const StrategyProblem& problem, const StrategyConfig& config) {
    if (config.answer_neighbors == 0 || !problem.reply_count || !problem.answer_count || !problem.leaf ||
        !problem.related_roots) {
        throw std::invalid_argument("invalid strategy search input");
    }
    StrategyResult result;
    if (problem.root_count == 0) {
        return result;
    }
    Evaluator evaluator{problem, config, result};
    if (config.mode == StrategyMode::RandomSampling) {
        run_random(problem, config, evaluator);
        return result;
    }

    const bool use_tabu = config.mode == StrategyMode::Tabu;
    std::mt19937_64 engine(config.seed);
    Strategy current = initial_strategy(problem, static_cast<std::size_t>(engine() % problem.root_count), config.seed);
    auto current_score = evaluator.evaluate(current);
    if (!current_score) {
        return result;
    }
    // 根手ごとに改善済みの返し手を残し、戻った時に再利用する
    std::map<std::size_t, Strategy> memory{{current.root, current}};
    std::vector<std::size_t> visits(problem.root_count, 0);
    ++visits[current.root];
    std::set<std::vector<std::size_t>> seen{key_of(current)};
    std::deque<std::pair<Attribute, std::size_t>> tabu;
    std::size_t stall = 0;
    bool descended = false;

    // {
    //   責務: [recall: 根手の記憶済み戦略、無ければ初期戦略を返す],
    //   引数: [root: 根手], 戻り値: [戦略]
    // }
    const auto recall = [&](std::size_t root) {
        const auto found = memory.find(root);
        return found != memory.end() ? found->second : initial_strategy(problem, root, config.seed);
    };

    while (result.iterations < config.max_iterations && !result.budget_exhausted) {
        ++result.iterations;
        while (!tabu.empty() && tabu.front().second < result.iterations) {
            tabu.pop_front();
        }
        // {
        //   責務: [forbidden: 属性が禁止中かを調べる],
        //   引数: [attribute: 属性], 戻り値: [禁止中なら true]
        // }
        const auto forbidden = [&tabu](const Attribute& attribute) {
            return std::any_of(tabu.begin(), tabu.end(),
                               [&attribute](const auto& entry) { return entry.first == attribute; });
        };

        std::vector<std::pair<Strategy, Attribute>> moves;
        const std::size_t worst = current_score->worst;
        const std::size_t count = problem.answer_count(current.root, worst);
        const auto offset = static_cast<std::size_t>(engine() % count);
        for (std::size_t i = 0; i < count && moves.size() < config.answer_neighbors; ++i) {
            const std::size_t answer = (offset + i) % count;
            if (answer == current.answers[worst]) {
                continue;
            }
            Strategy next = current;
            next.answers[worst] = answer;
            moves.push_back({std::move(next), Attribute{0, current.root, worst, answer}});
        }
        std::vector<std::size_t> related = problem.related_roots(current.root);
        std::shuffle(related.begin(), related.end(), engine);
        for (std::size_t i = 0; i < related.size() && i < config.root_neighbors; ++i) {
            moves.push_back({recall(related[i]), Attribute{1, related[i], 0, 0}});
        }

        std::optional<std::pair<Strategy, Score>> chosen;
        Attribute left{};
        const int best_before = result.best_value;
        for (auto& [next, attribute] : moves) {
            const int previous_best = result.best_value;
            const auto score = evaluator.evaluate(next);
            if (!score) {
                return result;
            }
            // aspiration: 大域最良を超える手は禁止を無視する
            if (use_tabu && forbidden(attribute) && score->value <= previous_best) {
                continue;
            }
            if (!chosen || better(*score, chosen->second)) {
                left = attribute[0] == 1 ? Attribute{1, current.root, 0, 0}
                                         : Attribute{0, current.root, worst, current.answers[worst]};
                chosen = {std::move(next), *score};
            }
        }

        const bool improved = chosen && chosen->second.value > current_score->value;
        // tabuなしの局所探索は、良くなる手が無ければ別の根手から再開する
        const bool stuck = !use_tabu && (!chosen || !better(chosen->second, *current_score));
        if (chosen && !stuck) {
            descended = descended || chosen->second.value < current_score->value;
            if (use_tabu && config.tenure > 0) {
                tabu.emplace_back(left, result.iterations + config.tenure);
            }
            current = std::move(chosen->first);
            current_score = chosen->second;
        } else if (!chosen && !tabu.empty()) {
            tabu.pop_front();
        }
        if (descended && result.best_value > best_before) {
            ++result.escapes;
            descended = false;
        }
        stall = result.best_value > best_before || improved ? 0 : stall + 1;

        if (stuck || (use_tabu && stall >= config.stall_limit)) {
            const std::size_t least = *std::min_element(visits.begin(), visits.end());
            std::vector<std::size_t> pool;
            for (std::size_t root = 0; root < visits.size(); ++root) {
                if (visits[root] == least) {
                    pool.push_back(root);
                }
            }
            current = recall(pool[engine() % pool.size()]);
            current_score = evaluator.evaluate(current);
            if (!current_score) {
                return result;
            }
            stall = 0;
            ++result.diversifications;
        }
        memory[current.root] = current;
        ++visits[current.root];
        if (!seen.insert(key_of(current)).second) {
            ++result.revisits;
        }
    }
    return result;
}

} // namespace kadoka::tabu
