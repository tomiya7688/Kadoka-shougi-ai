#include "kadoka/gumbel/gumbel_search.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <random>
#include <stdexcept>

namespace kadoka::gumbel {

/*
{
  "責務": "候補数 count と seed から、Gumbel(0,1) 雑音を count 個作る",
  "引数": { "count": "作る個数", "seed": "乱数seed" },
  "戻り値": "雑音の列",
  "処理": ["std::mt19937_64 の出力から一様乱数を作り、-log(-log(u)) を取る"]
}
*/
std::vector<double> gumbel_noise(std::size_t count, std::uint64_t seed) {
    std::mt19937_64 engine(seed);
    // 2^53 で割った中点は (0,1) の内側にあり、log の引数が0にならない。
    constexpr double kScale = 9007199254740992.0;
    std::vector<double> noise;
    noise.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint64_t bits = engine() >> 11;
        const double u = (static_cast<double>(bits) + 0.5) / kScale;
        noise.push_back(-std::log(-std::log(u)));
    }
    return noise;
}

/*
{
  "責務": "スコアの大きい順に k 個の添字を取り出す",
  "引数": { "scores": "各候補のスコア", "k": "取り出す個数" },
  "戻り値": "スコアの大きい順の添字の列。同点は添字の小さい方を先にする",
  "処理": ["添字を並べ、(スコア降順, 添字昇順) で stable_sort し、先頭 k 件を返す"]
}
*/
std::vector<std::size_t> top_k_indices(const std::vector<double>& scores, std::size_t k) {
    std::vector<std::size_t> order(scores.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&scores](std::size_t lhs, std::size_t rhs) { return scores[lhs] > scores[rhs]; });
    if (order.size() > k) {
        order.resize(k);
    }
    return order;
}

/*
{
  "責務": "候補数と予算から、Sequential Halving の段の計画を作る",
  "引数": { "candidates": "最初に入れる候補数", "budget": "使ってよい評価の総数" },
  "戻り値": "段の列",
  "処理": ["段数 P を数え、段の予算を budget / P（1以上）にし、候補数を半分ずつ減らしながら各段の評価回数を決める"]
}
*/
std::vector<SequentialHalvingPhase> plan_sequential_halving(std::size_t candidates, std::size_t budget) {
    std::vector<SequentialHalvingPhase> plan;
    if (candidates == 0) {
        return plan;
    }
    std::size_t rounds = 0;
    for (std::size_t n = candidates; n > 1; n = std::max<std::size_t>(1, n / 2)) {
        ++rounds;
    }
    rounds = std::max<std::size_t>(1, rounds);
    const std::size_t phase_budget = std::max<std::size_t>(1, budget / rounds);

    std::size_t remaining = candidates;
    for (std::size_t phase = 0; phase < rounds; ++phase) {
        SequentialHalvingPhase entry;
        entry.candidates = remaining;
        entry.visits_per_candidate = std::max<std::size_t>(1, phase_budget / remaining);
        plan.push_back(entry);
        remaining = std::max<std::size_t>(1, remaining / 2);
    }
    return plan;
}

/*
{
  "責務": "評価済みの候補の平均 Q と根の value から、混合価値を求める",
  "引数": { "root_value": "根の value", "policy": "方策の確率", "visits": "評価回数", "q": "平均 Q" },
  "戻り値": "混合価値 v_mix",
  "処理": ["N と評価済みの Σπ・Σπq を求め、(v + N/Σπ·Σπq) / (1+N) を返す"]
}
*/
double mixed_value(double root_value, const std::vector<double>& policy, const std::vector<std::size_t>& visits,
                   const std::vector<double>& q) {
    std::size_t total_visits = 0;
    double sum_pi = 0.0;
    double sum_pi_q = 0.0;
    for (std::size_t a = 0; a < visits.size(); ++a) {
        total_visits += visits[a];
        if (visits[a] > 0) {
            sum_pi += policy[a];
            sum_pi_q += policy[a] * q[a];
        }
    }
    if (total_visits == 0 || sum_pi <= 0.0) {
        return root_value;
    }
    const double n = static_cast<double>(total_visits);
    return (root_value + (n / sum_pi) * sum_pi_q) / (1.0 + n);
}

/*
{
  "責務": "補完価値 q を sigma 変換する",
  "引数": { "q": "補完価値", "max_visit_count": "評価回数の最大値", "config": "設定" },
  "戻り値": "sigma(q)",
  "処理": ["(c_visit + max_visit_count) * c_scale * q を計算する"]
}
*/
double sigma_transform(double q, std::size_t max_visit_count, const GumbelConfig& config) {
    return (config.c_visit + static_cast<double>(max_visit_count)) * config.c_scale * q;
}

/*
{
  "責務": "全合法手の補完価値を求める",
  "引数": { "root_value": "根の value", "policy": "方策の確率", "visits": "評価回数", "q": "平均 Q" },
  "戻り値": "補完価値の列",
  "処理": ["混合価値を求め、評価回数が0の候補だけ置き換える"]
}
*/
std::vector<double> completed_q_values(double root_value, const std::vector<double>& policy,
                                       const std::vector<std::size_t>& visits, const std::vector<double>& q) {
    const double mixed = mixed_value(root_value, policy, visits, q);
    std::vector<double> completed(visits.size());
    for (std::size_t a = 0; a < visits.size(); ++a) {
        completed[a] = visits[a] > 0 ? q[a] : mixed;
    }
    return completed;
}

/*
{
  "責務": "値の列を softmax で確率の列にする",
  "引数": { "values": "実数の列" },
  "戻り値": "和が1の確率の列",
  "処理": ["最大値を引いて exp を取り、和で割る"]
}
*/
std::vector<double> softmax(const std::vector<double>& values) {
    if (values.empty()) {
        return {};
    }
    const double max_value = *std::max_element(values.begin(), values.end());
    std::vector<double> result(values.size());
    double total = 0.0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        result[i] = std::exp(values[i] - max_value);
        total += result[i];
    }
    for (double& p : result) {
        p /= total;
    }
    return result;
}

/*
{
  "責務": "Gumbel AlphaZero/MuZero の根の探索を行い、選んだ手と改善後の方策を返す",
  "引数": { "config": "設定", "problem": "根の入力" },
  "戻り値": "GumbelResult",
  "処理": [
    "1: softmax と Gumbel 雑音を作り、logits + 雑音 の上位 m 件を候補にする",
    "2: 段ごとに残っている候補を評価し、予算切れか nullopt で止める",
    "3: 段の終わりに上位半分を残す",
    "4: 候補の中で logits + 雑音 + sigma(補完価値) が最大の手を選ぶ",
    "5: 全合法手の softmax(logits + sigma(補完価値)) を改善後の方策にする"
  ],
  "エラー": "max_considered_actions が0なら std::invalid_argument",
  "副作用": ["problem.simulate を呼ぶ"]
}
*/
GumbelResult run_gumbel_search(const GumbelConfig& config, const GumbelProblem& problem) {
    if (config.max_considered_actions == 0) {
        throw std::invalid_argument("max_considered_actions は1以上が必要です");
    }
    GumbelResult result;
    const std::size_t n = problem.logits.size();
    if (n == 0) {
        result.stop = GumbelStopReason::NoActions;
        return result;
    }

    const std::vector<double> policy = softmax(problem.logits);
    const std::vector<double> noise = gumbel_noise(n, config.seed);
    std::vector<double> gumbel_scores(n);
    for (std::size_t a = 0; a < n; ++a) {
        gumbel_scores[a] = problem.logits[a] + noise[a];
    }

    std::vector<std::size_t> visits(n, 0);
    std::vector<double> q_sum(n, 0.0);
    std::size_t used = 0;
    std::vector<std::size_t> considered;

    const std::size_t budget = config.simulation_budget;
    if (budget == 0) {
        // 評価できないので、Gumbel top-1 をそのまま選ぶ。
        considered = top_k_indices(gumbel_scores, 1);
        result.stop = GumbelStopReason::BudgetExhausted;
    } else {
        const std::size_t m = std::min({config.max_considered_actions, budget, n});
        considered = top_k_indices(gumbel_scores, m);
        std::vector<std::size_t> survivors = considered;
        result.stop = GumbelStopReason::Completed;

        // 補完価値を、現在の評価記録から作る（段の終わりの半分選びと最終選択で共通）。
        const auto current_completed = [&]() {
            std::vector<double> mean_q(n, 0.0);
            for (std::size_t a = 0; a < n; ++a) {
                if (visits[a] > 0) {
                    mean_q[a] = q_sum[a] / static_cast<double>(visits[a]);
                }
            }
            return completed_q_values(problem.root_value, policy, visits, mean_q);
        };

        for (const SequentialHalvingPhase& phase : plan_sequential_halving(m, budget)) {
            bool exhausted = false;
            for (std::size_t a : survivors) {
                for (std::size_t v = 0; v < phase.visits_per_candidate && !exhausted; ++v) {
                    if (used >= budget) {
                        exhausted = true;
                        break;
                    }
                    const std::optional<double> value = problem.simulate(a);
                    if (!value) {
                        exhausted = true;
                        break;
                    }
                    visits[a] += 1;
                    q_sum[a] += *value;
                    used += 1;
                }
                if (exhausted) {
                    break;
                }
            }
            if (exhausted) {
                result.stop = GumbelStopReason::BudgetExhausted;
                break;
            }
            if (survivors.size() > 1) {
                const std::vector<double> completed = current_completed();
                const std::size_t max_visit = *std::max_element(visits.begin(), visits.end());
                std::vector<double> halving_scores(survivors.size());
                for (std::size_t i = 0; i < survivors.size(); ++i) {
                    const std::size_t a = survivors[i];
                    halving_scores[i] = gumbel_scores[a] + sigma_transform(completed[a], max_visit, config);
                }
                const std::vector<std::size_t> order =
                    top_k_indices(halving_scores, std::max<std::size_t>(1, survivors.size() / 2));
                std::vector<std::size_t> next;
                next.reserve(order.size());
                for (std::size_t i : order) {
                    next.push_back(survivors[i]);
                }
                survivors = next;
            }
        }
    }

    // 最終の補完価値と改善後の方策を作る。
    std::vector<double> mean_q(n, 0.0);
    for (std::size_t a = 0; a < n; ++a) {
        if (visits[a] > 0) {
            mean_q[a] = q_sum[a] / static_cast<double>(visits[a]);
        }
    }
    const std::vector<double> completed = completed_q_values(problem.root_value, policy, visits, mean_q);
    const std::size_t max_visit = *std::max_element(visits.begin(), visits.end());

    std::vector<double> final_logits(n);
    for (std::size_t a = 0; a < n; ++a) {
        final_logits[a] = problem.logits[a] + sigma_transform(completed[a], max_visit, config);
    }

    // 候補の中で、Gumbel 雑音を含むスコアが最大の手を選ぶ（同点は先に並んだ候補）。
    std::optional<std::size_t> best;
    double best_score = 0.0;
    for (std::size_t a : considered) {
        const double score = final_logits[a] + noise[a];
        if (!best || score > best_score) {
            best = a;
            best_score = score;
        }
    }

    result.selected_action = best;
    result.improved_policy = softmax(final_logits);
    result.visit_counts = visits;
    result.completed_q = completed;
    result.simulations_used = used;
    result.considered_actions = considered.size();
    return result;
}

} // namespace kadoka::gumbel
