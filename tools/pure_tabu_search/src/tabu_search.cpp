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

/* {
  "責務": "Evaluations: 評価値の記録と予算・最良の更新をまとめる",
  "フィールド": ["cache: 候補ごとの評価値（評価できたものだけ）", "config/scorer: 設定と評価関数", "result: 結果の記録先"]
} */
struct Evaluations {
    std::vector<std::optional<int>> cache;
    const TabuConfig& config;
    const RootScorer& scorer;
    TabuResult& result;

    /* {
      "責務": "ensure: 候補の評価値を用意する（評価済みなら何もしない）",
      "引数": "index: 候補番号",
      "戻り値": "評価値があれば true。評価回数の上限か予算切れなら false",
      "副作用": "cache と result の評価数・最良を更新する"
    } */
    bool ensure(std::size_t index) {
        if (cache[index]) {
            return true;
        }
        if (config.max_evaluations != 0 && result.evaluations >= config.max_evaluations) {
            return false;
        }
        const std::optional<int> score = scorer(index);
        if (!score) {
            return false;
        }
        cache[index] = score;
        ++result.evaluations;
        if (!result.best_index || *score > result.best_score) {
            result.best_index = index;
            result.best_score = *score;
        }
        return true;
    }

    /* {
      "責務": "record: 選んだ候補を1反復として記録する",
      "引数": "index: 評価済みの候補番号",
      "戻り値": "なし",
      "副作用": "result の反復の記録を伸ばす"
    } */
    void record(std::size_t index) {
        result.trace.push_back(index);
        result.trace_scores.push_back(*cache[index]);
        result.best_history.push_back(result.best_score);
        ++result.iterations;
    }
};

/* {
  "責務": "TabuAttribute: 構造的近傍の tabu 属性1件",
  "フィールド": ["kind: 移動元・移動先・候補自体の区別", "value: 属性の値"]
} */
struct TabuAttribute {
    enum class Kind : std::uint8_t { Origin, Target, Candidate };
    Kind kind;
    std::size_t value;
};

} // namespace

// {
//   責務: [run_tabu_search: 候補番号の範囲をtabu付きの近傍探索で歩き、評価値が最も高い候補を返す],
//   処理: [1: 近傍の大きさを検査する] [2: seedで並べ順を決める] [3: 反復ごとに近傍を作り未評価を評価する]
//   [4: 近傍の最良を選んでtabuに加える] [5: 最良が更新されたらtabuを解除する（設定時）],
//   引数: [candidate_count: 候補の数] [config: 探索の設定] [scorer: 候補の評価関数],
//   戻り値: [result: 最良候補・評価・反復の記録・停止理由],
//   副作用: [評価関数を呼ぶ],
//   エラー: [neighborhood_size が0ならinvalid_argument]
// }
TabuResult run_tabu_search(std::size_t candidate_count, const TabuConfig& config, const RootScorer& scorer) {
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
        // 評価済みの候補だけで進む反復は評価関数を呼ばないので、反復の先頭で停止判定を確かめる（#542）
        if (config.time_up && config.time_up()) {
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
            if (config.max_evaluations != 0 && result.evaluations >= config.max_evaluations) {
                result.stop = StopReason::BudgetExhausted;
                return result;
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
        result.trace_scores.push_back(*cache[chosen]);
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

// {
//   責務: [run_random_search: seedの並べ順で候補を重複なしに評価する対照],
//   引数: [candidate_count: 候補の数] [config: 設定] [scorer: 評価関数],
//   戻り値: [result: 評価の記録と停止理由],
//   処理: [1: 並べ順を作る] [2: 予算の範囲で順に評価して記録する]
// }
TabuResult run_random_search(std::size_t candidate_count, const TabuConfig& config, const RootScorer& scorer) {
    TabuResult result;
    if (candidate_count == 0) {
        result.stop = StopReason::NoCandidates;
        return result;
    }
    Evaluations values{std::vector<std::optional<int>>(candidate_count), config, scorer, result};
    for (const std::size_t index : make_order(candidate_count, config.seed)) {
        if ((config.time_up && config.time_up()) || !values.ensure(index)) {
            result.stop = StopReason::BudgetExhausted;
            return result;
        }
        values.record(index);
    }
    result.stop = StopReason::IterationLimit;
    return result;
}

// {
//   責務: [run_structured_tabu_search: 移動元か移動先を共有する候補を近傍にして歩く],
//   引数: [candidates: 候補の属性] [config: 設定] [scorer: 評価関数],
//   戻り値: [result: 最良候補・反復の記録・再出発回数・停止理由],
//   処理: [1: 初期解を評価する] [2: 近傍を作り評価する] [3: 許される最良へ移り属性をtabuにする] [4: 行き詰まりと停滞で再出発する],
//   副作用: [評価関数を呼ぶ],
//   エラー: [neighborhood_size が0ならinvalid_argument]
// }
TabuResult run_structured_tabu_search(std::span<const CandidateAttributes> candidates, const TabuConfig& config,
                                      const RootScorer& scorer) {
    if (config.neighborhood_size == 0) {
        throw std::invalid_argument("neighborhood_size must be at least 1");
    }
    TabuResult result;
    const std::size_t count = candidates.size();
    if (count == 0) {
        result.stop = StopReason::NoCandidates;
        return result;
    }
    const auto order = make_order(count, config.seed);
    Evaluations values{std::vector<std::optional<int>>(count), config, scorer, result};
    // 反復ごとに加えた属性の組（古い順）
    std::deque<std::vector<TabuAttribute>> tabu;
    const auto is_forbidden = [&](std::size_t index) {
        for (const auto& step : tabu) {
            for (const auto& attribute : step) {
                const auto& candidate = candidates[index];
                if ((attribute.kind == TabuAttribute::Kind::Origin &&
                     static_cast<std::size_t>(candidate.origin) == attribute.value) ||
                    (attribute.kind == TabuAttribute::Kind::Target &&
                     static_cast<std::size_t>(candidate.target) == attribute.value) ||
                    (attribute.kind == TabuAttribute::Kind::Candidate && index == attribute.value)) {
                    return true;
                }
            }
        }
        return false;
    };

    std::size_t current = order.front();
    std::size_t stagnation = 0;
    for (std::size_t iteration = 0; iteration < config.max_iterations; ++iteration) {
        if (config.time_up && config.time_up()) {
            result.stop = StopReason::BudgetExhausted;
            return result;
        }
        if (iteration == 0) {
            if (!values.ensure(current)) {
                result.stop = StopReason::BudgetExhausted;
                return result;
            }
            values.record(current);
            continue;
        }

        // 近傍: 未評価を並べ順で先に、次に評価済みを評価値の高い順に取る。aspiration が無ければ tabu は除く
        std::vector<std::size_t> pool;
        std::vector<std::size_t> evaluated;
        for (const std::size_t index : order) {
            const bool shares = candidates[index].origin == candidates[current].origin ||
                                candidates[index].target == candidates[current].target;
            if (index == current || !shares || (!config.aspiration_on_best_update && is_forbidden(index))) {
                continue;
            }
            (values.cache[index] ? evaluated : pool).push_back(index);
        }
        std::stable_sort(evaluated.begin(), evaluated.end(), [&values](std::size_t lhs, std::size_t rhs) {
            return *values.cache[lhs] > *values.cache[rhs];
        });
        pool.insert(pool.end(), evaluated.begin(), evaluated.end());
        pool.resize(std::min(pool.size(), config.neighborhood_size));

        const int best_before = result.best_score;
        std::optional<std::size_t> chosen;
        for (const std::size_t index : pool) {
            if (!values.ensure(index)) {
                result.stop = StopReason::BudgetExhausted;
                return result;
            }
            // tabu の候補は大域の最良を更新する時だけ許す（aspiration）
            if (is_forbidden(index) && *values.cache[index] <= best_before) {
                continue;
            }
            if (!chosen || *values.cache[index] > *values.cache[*chosen]) {
                chosen = index;
            }
        }

        const bool stuck = config.stagnation_limit != 0 && stagnation >= config.stagnation_limit;
        if (!chosen || stuck) {
            const auto unevaluated =
                std::find_if(order.begin(), order.end(), [&values](std::size_t index) { return !values.cache[index]; });
            if (unevaluated != order.end()) {
                if (!values.ensure(*unevaluated)) {
                    result.stop = StopReason::BudgetExhausted;
                    return result;
                }
                current = *unevaluated;
                tabu.clear();
                stagnation = 0;
                ++result.restarts;
                values.record(current);
                continue;
            }
            if (!chosen) {
                // 未評価が無く移れる近傍も無いので、tabu を空にして現在解に留まる
                tabu.clear();
                values.record(current);
                continue;
            }
        }

        if (config.tenure > 0) {
            std::vector<TabuAttribute> step;
            if (candidates[*chosen].origin != candidates[current].origin) {
                step.push_back({TabuAttribute::Kind::Origin, static_cast<std::size_t>(candidates[current].origin)});
            }
            if (candidates[*chosen].target != candidates[current].target) {
                step.push_back({TabuAttribute::Kind::Target, static_cast<std::size_t>(candidates[current].target)});
            }
            if (step.empty()) {
                step.push_back({TabuAttribute::Kind::Candidate, current});
            }
            tabu.push_back(std::move(step));
            while (tabu.size() > config.tenure) {
                tabu.pop_front();
            }
        }
        current = *chosen;
        stagnation = result.best_score > best_before ? 0 : stagnation + 1;
        values.record(current);
    }
    result.stop = StopReason::IterationLimit;
    return result;
}

} // namespace kadoka::tabu
