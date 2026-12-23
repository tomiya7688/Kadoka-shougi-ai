#include "kadoka/gumbel_search/gumbel_search.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <string>

namespace kadoka::gumbel_search {
namespace {

/* {
  "責務": "require_finite_span: 値の列が全て有限であることを確かめる",
  "処理": [
    "1: 各要素が有限か検査する"
  ],
  "引数": {
    "values": "検査する値の列",
    "name": "エラー文に出す名前"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "非有限の要素があれば invalid_argument"
} */
void require_finite_span(std::span<const double> values, const char* name) {
    for (const double value : values) {
        if (!std::isfinite(value))
            throw std::invalid_argument(std::string(name) + " must be finite");
    }
}

/* {
  "責務": "require_valid_config: 完了 Q 値の係数が負でなく有限であることを確かめる",
  "処理": [
    "1: c_visit と c_scale が有限かつ0以上か検査する"
  ],
  "引数": {
    "config": "検査する係数"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正なら invalid_argument"
} */
void require_valid_config(const GumbelConfig& config) {
    if (!std::isfinite(config.c_visit) || config.c_visit < 0.0 || !std::isfinite(config.c_scale) ||
        config.c_scale < 0.0)
        throw std::invalid_argument("GumbelConfig values must be finite and non-negative");
}

/* {
  "責務": "softmax_of: logits から方策 π（和が1）を計算する",
  "処理": [
    "1: 最大値を引いて指数を取る（数値安定化）",
    "2: 和で割る"
  ],
  "引数": {
    "logits": "行動ごとの対数尤度（有限値）"
  },
  "戻り値": "行動ごとの確率",
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<double> softmax_of(std::span<const double> logits) {
    std::vector<double> probs(logits.size(), 0.0);
    if (logits.empty())
        return probs;
    const double max_logit = *std::max_element(logits.begin(), logits.end());
    double total = 0.0;
    for (std::size_t i = 0; i < logits.size(); ++i) {
        probs[i] = std::exp(logits[i] - max_logit);
        total += probs[i];
    }
    for (double& p : probs)
        p /= total;
    return probs;
}

/* {
  "責務": "action_score: 行動の Gumbel 付きスコア g + logits + sigma(完了 Q) を計算する",
  "処理": [
    "1: 完了 Q 値を sigma で変換する",
    "2: g + logits に加える"
  ],
  "引数": {
    "action": "行動の添字",
    "gumbels": "Gumbel 値",
    "logits": "対数尤度",
    "completed": "完了 Q 値",
    "max_visits": "全行動の訪問回数の最大値",
    "config": "係数"
  },
  "戻り値": "スコア",
  "副作用": "なし",
  "エラー": "なし"
} */
double action_score(std::size_t action, std::span<const double> gumbels, std::span<const double> logits,
                    std::span<const double> completed, std::uint32_t max_visits, const GumbelConfig& config) {
    return gumbels[action] + logits[action] + sigma(completed[action], max_visits, config);
}

} // namespace

/* {
  "責務": "sample_gumbels: 標準 Gumbel 分布に従う値を count 個サンプリングする",
  "処理": [
    "1: 一様乱数を開区間 (0,1) で引く",
    "2: 二重対数の逆変換で Gumbel 値にする"
  ],
  "引数": {
    "count": "サンプル数",
    "rng": "乱数生成器"
  },
  "戻り値": "Gumbel 値の列",
  "副作用": "rng の内部状態が進む",
  "エラー": "なし"
} */
std::vector<double> sample_gumbels(std::size_t count, std::mt19937_64& rng) {
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    std::vector<double> gumbels;
    gumbels.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        double u = uniform(rng);
        // log(0) を避けるため、0 と 1 は引き直す。
        while (u <= 0.0 || u >= 1.0)
            u = uniform(rng);
        gumbels.push_back(-std::log(-std::log(u)));
    }
    return gumbels;
}

/* {
  "責務": "gumbel_top_k: logits に Gumbel 値を加えたスコアの上位 k 個の行動を、スコアの降順で返す",
  "処理": [
    "1: 長さと有限性を検証する",
    "2: スコア = logits + gumbels を計算する",
    "3: スコアの降順（同点は添字の小さい順）で上位 min(k, 行動数) 個を選ぶ"
  ],
  "引数": {
    "logits": "行動ごとの対数尤度",
    "gumbels": "行動ごとの Gumbel 値",
    "k": "選ぶ個数"
  },
  "戻り値": "選んだ行動の添字",
  "副作用": "なし",
  "エラー": "長さ不一致・非有限値は invalid_argument"
} */
std::vector<std::size_t> gumbel_top_k(std::span<const double> logits, std::span<const double> gumbels, std::size_t k) {
    if (logits.size() != gumbels.size())
        throw std::invalid_argument("logits and gumbels must have the same size");
    require_finite_span(logits, "logits");
    require_finite_span(gumbels, "gumbels");

    std::vector<double> scores(logits.size());
    for (std::size_t i = 0; i < logits.size(); ++i)
        scores[i] = logits[i] + gumbels[i];

    std::vector<std::size_t> order(logits.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    const std::size_t take = std::min(k, logits.size());
    // 同点は添字の小さい方を先にして、結果を決定的にする。
    std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(take), order.end(),
                      [&scores](std::size_t a, std::size_t b) {
                          if (scores[a] != scores[b])
                              return scores[a] > scores[b];
                          return a < b;
                      });
    order.resize(take);
    return order;
}

/* {
  "責務": "completed_q: 未訪問の行動を混合価値 v_mix で補い、全行動の完了 Q 値を返す",
  "処理": [
    "1: 長さと有限性を検証する",
    "2: softmax で π を求め、訪問済みの Σπ と Σπ・q を計算する",
    "3: v_mix = (root_value + N・Σπq/Σπ) / (1 + N) を計算する",
    "4: 訪問済みは q、未訪問は v_mix を返す"
  ],
  "引数": {
    "logits": "行動ごとの対数尤度",
    "visits": "行動ごとの訪問回数",
    "q_values": "行動ごとの平均 Q 値",
    "root_value": "根局面の価値"
  },
  "戻り値": "行動ごとの完了 Q 値",
  "副作用": "なし",
  "エラー": "長さ不一致・非有限値は invalid_argument"
} */
std::vector<double> completed_q(std::span<const double> logits, std::span<const std::uint32_t> visits,
                                std::span<const double> q_values, double root_value) {
    if (logits.size() != visits.size() || logits.size() != q_values.size())
        throw std::invalid_argument("logits, visits and q_values must have the same size");
    require_finite_span(logits, "logits");
    require_finite_span(q_values, "q_values");
    if (!std::isfinite(root_value))
        throw std::invalid_argument("root_value must be finite");

    const std::vector<double> probs = softmax_of(logits);
    double total_visits = 0.0;
    double visited_prob = 0.0;
    double visited_prob_q = 0.0;
    for (std::size_t i = 0; i < logits.size(); ++i) {
        if (visits[i] == 0)
            continue;
        total_visits += static_cast<double>(visits[i]);
        visited_prob += probs[i];
        visited_prob_q += probs[i] * q_values[i];
    }

    // 訪問済みが無ければ混合価値は根局面の価値そのものになる。
    double v_mix = root_value;
    if (total_visits > 0.0 && visited_prob > 0.0)
        v_mix = (root_value + total_visits * visited_prob_q / visited_prob) / (1.0 + total_visits);

    std::vector<double> completed(logits.size());
    for (std::size_t i = 0; i < logits.size(); ++i)
        completed[i] = visits[i] > 0 ? q_values[i] : v_mix;
    return completed;
}

/* {
  "責務": "sigma: 完了 Q 値を方策改善のスコア項 (c_visit + max_visits) * c_scale * q へ変換する",
  "処理": [
    "1: 係数と q の有限性を検証する",
    "2: 式を計算する"
  ],
  "引数": {
    "q": "完了 Q 値",
    "max_visits": "訪問回数の最大値",
    "config": "係数"
  },
  "戻り値": "変換後のスコア項",
  "副作用": "なし",
  "エラー": "不正な係数・非有限の q は invalid_argument"
} */
double sigma(double q, std::uint32_t max_visits, const GumbelConfig& config) {
    require_valid_config(config);
    if (!std::isfinite(q))
        throw std::invalid_argument("q must be finite");
    return (config.c_visit + static_cast<double>(max_visits)) * config.c_scale * q;
}

/* {
  "責務": "sequential_halving: 上位 top_k 個の候補を予算内で評価し、半分ずつ絞り込んで1つの行動を選ぶ",
  "処理": [
    "1: 入力を検証し、Gumbel top-k で候補を選ぶ",
    "2: 各段で残りの候補に予算 budget / (段数 * 残り数) 回ずつ評価し、予算を超えない",
    "3: 各段の後、スコアの降順で残りの半分（切り上げ）を残す",
    "4: 残りが1つか予算が尽きたら、残りのうちスコア最大の行動を返す"
  ],
  "引数": {
    "logits": "行動ごとの対数尤度",
    "gumbels": "行動ごとの Gumbel 値",
    "root_value": "根局面の価値",
    "budget": "シミュレーションの上限回数",
    "top_k": "最初に残す候補数",
    "config": "完了 Q 値の係数",
    "evaluate": "1回の評価を行い有限の価値を返す関数"
  },
  "戻り値": "HalvingResult",
  "副作用": "evaluate を最大 budget 回呼ぶ",
  "エラー": "不正な入力・評価値の非有限は invalid_argument",
  "補足": "候補が1つなら評価せずにその行動を返す"
} */
HalvingResult sequential_halving(std::span<const double> logits, std::span<const double> gumbels, double root_value,
                                 std::size_t budget, std::size_t top_k, const GumbelConfig& config,
                                 const EvaluateFn& evaluate) {
    if (logits.empty())
        throw std::invalid_argument("logits must not be empty");
    if (logits.size() != gumbels.size())
        throw std::invalid_argument("logits and gumbels must have the same size");
    if (budget == 0 || top_k == 0)
        throw std::invalid_argument("budget and top_k must be positive");
    if (!std::isfinite(root_value))
        throw std::invalid_argument("root_value must be finite");
    if (!evaluate)
        throw std::invalid_argument("evaluate must be callable");
    require_valid_config(config);

    const std::size_t action_count = logits.size();
    const std::vector<std::size_t> candidates = gumbel_top_k(logits, gumbels, std::min(top_k, action_count));

    HalvingResult result;
    result.visits.assign(action_count, 0);
    std::vector<double> q_sum(action_count, 0.0);

    // 段数は ceil(log2 m)。候補が1つなら段は無い。
    std::size_t phases = 0;
    while ((std::size_t{1} << phases) < candidates.size())
        ++phases;

    std::vector<std::size_t> remaining = candidates;
    std::size_t used = 0;

    // 現在の訪問と平均 Q から、全行動の完了 Q 値とスコアを計算する。
    auto current_scores = [&](std::span<const std::size_t> targets) {
        std::vector<double> mean_q(action_count, 0.0);
        std::uint32_t max_visits = 0;
        for (std::size_t i = 0; i < action_count; ++i) {
            if (result.visits[i] > 0)
                mean_q[i] = q_sum[i] / static_cast<double>(result.visits[i]);
            max_visits = std::max(max_visits, result.visits[i]);
        }
        const std::vector<double> completed = completed_q(logits, result.visits, mean_q, root_value);
        std::vector<double> scores;
        scores.reserve(targets.size());
        for (const std::size_t action : targets)
            scores.push_back(action_score(action, gumbels, logits, completed, max_visits, config));
        return scores;
    };

    for (std::size_t phase = 0; phase < phases && remaining.size() > 1 && used < budget; ++phase) {
        // 1候補あたりの回数。少なくとも1回は評価する。
        const std::size_t per_candidate = std::max<std::size_t>(1, budget / (phases * remaining.size()));
        bool exhausted = false;
        for (const std::size_t action : remaining) {
            for (std::size_t t = 0; t < per_candidate; ++t) {
                if (used >= budget) {
                    exhausted = true;
                    break;
                }
                const double value = evaluate(action);
                if (!std::isfinite(value))
                    throw std::invalid_argument("evaluate must return a finite value");
                result.visits[action] += 1;
                q_sum[action] += value;
                ++used;
            }
            if (exhausted)
                break;
        }

        // 予算が尽きた段でも、訪問した候補だけで絞り込んでから終わる。
        const std::vector<double> scores = current_scores(remaining);
        std::vector<std::size_t> order(remaining.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            if (scores[a] != scores[b])
                return scores[a] > scores[b];
            return remaining[a] < remaining[b];
        });
        const std::size_t keep = (remaining.size() + 1) / 2;
        std::vector<std::size_t> next;
        next.reserve(keep);
        for (std::size_t i = 0; i < keep; ++i)
            next.push_back(remaining[order[i]]);
        remaining = std::move(next);
        if (exhausted)
            break;
    }

    // 残りが1つならそれを選ぶ。複数残った（予算切れ）時は、残りのうちスコア最大を選ぶ。
    if (remaining.size() == 1) {
        result.action = remaining.front();
    } else {
        const std::vector<double> scores = current_scores(remaining);
        std::size_t best = 0;
        for (std::size_t i = 1; i < remaining.size(); ++i) {
            if (scores[i] > scores[best] || (scores[i] == scores[best] && remaining[i] < remaining[best]))
                best = i;
        }
        result.action = remaining[best];
    }

    result.q_values.assign(action_count, 0.0);
    for (std::size_t i = 0; i < action_count; ++i) {
        if (result.visits[i] > 0)
            result.q_values[i] = q_sum[i] / static_cast<double>(result.visits[i]);
    }
    result.simulations_used = used;
    return result;
}

} // namespace kadoka::gumbel_search
