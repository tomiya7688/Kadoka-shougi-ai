#include "kadoka/tabu/tabu_search.hpp"

#include <algorithm>
#include <deque>
#include <numeric>
#include <random>
#include <stdexcept>
#include <utility>

namespace kadoka::tabu {

namespace {

// {
//   責務: [make_order: seedから候補番号の並べ替え順を決める（同じseedなら同じ順）],
//   引数: [count: 候補の数] [seed: 乱数seed],
//   戻り値: [order: 候補番号を並べ替えた列],
//   処理: [1: 0から候補番号を並べる] [2: mt19937_64 でFisher-Yatesの交換をする]
// }
std::vector<std::size_t> make_order(std::size_t count, std::uint64_t seed) {
    std::vector<std::size_t> order(count);
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::mt19937_64 engine(seed);
    for (std::size_t i = count; i > 1; --i) {
        const auto j = static_cast<std::size_t>(engine() % i);
        std::swap(order[i - 1], order[j]);
    }
    return order;
}

// {
//   責務: [is_tabu: 候補番号がtabu列に含まれるかを調べる],
//   引数: [tabu: 現在のtabu列（古い順）] [index: 調べる候補番号],
//   戻り値: [含まれていればtrue],
//   処理: [1: tabu列を先頭から比べる]
// }
bool is_tabu(const std::deque<std::size_t>& tabu, std::size_t index) {
    return std::find(tabu.begin(), tabu.end(), index) != tabu.end();
}

} // namespace

// {
//   責務: [run_tabu_search: 候補番号の範囲をtabu付きの近傍探索で歩き、評価値が最も高い候補を返す],
//   処理: [1: 近傍の大きさを検査する] [2: seedで並べ順を決める] [3: 反復ごとに停止条件を確かめ、近傍を作り未評価を評価する]
//   [4: 近傍の最良を選んでtabuに加える] [5: 最良が更新されたらtabuを解除する（設定時）],
//   引数: [candidate_count: 候補の数] [config: 探索の設定] [scorer: 候補の評価関数] [should_stop: 反復の先頭の停止条件（空なら無し）],
//   戻り値: [result: 最良候補・評価・反復の記録・停止理由],
//   副作用: [評価関数を呼ぶ],
//   エラー: [neighborhood_size が0ならinvalid_argument]
// }
TabuResult run_tabu_search(std::size_t candidate_count, const TabuConfig& config, const RootScorer& scorer,
                           const StopCheck& should_stop) {
    if (config.neighborhood_size == 0) {
        throw std::invalid_argument("neighborhood_size must be at least 1");
    }
    TabuResult result;
    if (candidate_count == 0) {
        result.stop = StopReason::NoCandidates;
        return result;
    }

    const auto order = make_order(candidate_count, config.seed);
    std::vector<std::size_t> rank(candidate_count);
    for (std::size_t position = 0; position < order.size(); ++position) {
        rank[order[position]] = position;
    }
    // 候補ごとの評価値の記録（同じ候補は再評価しない）
    std::vector<std::optional<int>> cache(candidate_count);
    // 古い順のtabu列（tenure を超えた分は捨てる）
    std::deque<std::size_t> tabu;

    for (std::size_t iteration = 0; iteration < config.max_iterations; ++iteration) {
        // 評価済みの候補だけの反復は評価関数を呼ばないので、ここで外部の停止条件（時間上限）を確かめる
        if (should_stop && should_stop()) {
            result.stop = StopReason::BudgetExhausted;
            return result;
        }
        // tabuでない候補を並べ順で集める。全候補がtabuなら最も古いtabuを解除する
        std::vector<std::size_t> free;
        while (true) {
            free.clear();
            for (const std::size_t index : order) {
                if (!is_tabu(tabu, index)) {
                    free.push_back(index);
                }
            }
            if (!free.empty() || tabu.empty()) {
                break;
            }
            tabu.pop_front();
        }

        // 近傍は未評価を並べ順で優先し、足りなければ評価済みを評価値の高い順に入れる
        std::vector<std::size_t> neighborhood;
        for (const std::size_t index : free) {
            if (neighborhood.size() >= config.neighborhood_size) {
                break;
            }
            if (!cache[index]) {
                neighborhood.push_back(index);
            }
        }
        if (neighborhood.size() < config.neighborhood_size) {
            std::vector<std::size_t> evaluated;
            for (const std::size_t index : free) {
                if (cache[index]) {
                    evaluated.push_back(index);
                }
            }
            // free は並べ順なので、同点は並べ順で先の候補が残る
            std::stable_sort(evaluated.begin(), evaluated.end(),
                             [&cache](std::size_t lhs, std::size_t rhs) { return *cache[lhs] > *cache[rhs]; });
            for (const std::size_t index : evaluated) {
                if (neighborhood.size() >= config.neighborhood_size) {
                    break;
                }
                neighborhood.push_back(index);
            }
        }

        // 近傍の未評価の候補を評価する。予算切れならそこで止め、今回の反復は数えない
        bool improved = false;
        for (const std::size_t index : neighborhood) {
            if (cache[index]) {
                continue;
            }
            const std::optional<int> score = scorer(index);
            if (!score) {
                result.stop = StopReason::BudgetExhausted;
                return result;
            }
            cache[index] = score;
            ++result.evaluations;
            if (!result.best_index || *score > result.best_score) {
                result.best_index = index;
                result.best_score = *score;
                improved = true;
            }
        }

        // 最良が更新されたら、設定に従ってtabuを全て解除する
        if (improved && config.aspiration_on_best_update) {
            tabu.clear();
        }

        // 近傍の中で評価値が最も高い候補を選ぶ（同点は並べ順で先）
        std::size_t chosen = neighborhood.front();
        for (const std::size_t index : neighborhood) {
            if (*cache[index] > *cache[chosen] || (*cache[index] == *cache[chosen] && rank[index] < rank[chosen])) {
                chosen = index;
            }
        }
        result.trace.push_back(chosen);
        if (config.tenure > 0) {
            tabu.push_back(chosen);
            while (tabu.size() > config.tenure) {
                tabu.pop_front();
            }
        }
        ++result.iterations;
        result.best_history.push_back(result.best_score);
    }

    result.stop = StopReason::IterationLimit;
    return result;
}

} // namespace kadoka::tabu
