#include "kadoka/tree_strategy/gumbel_root.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace kadoka::tree_strategy {
namespace {

/*
{
  "責務": {"require_finite": "値が有限であることを確かめる"},
  "処理": ["有限性を検証する"],
  "引数": {"value": "検査する値", "message": "エラーの内容"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"invalid_argument": "値が NaN または無限大"}
}
*/
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

/*
{
  "責務": {"require_finite_nonnegative": "値が0以上の有限値であることを確かめる"},
  "処理": ["有限性と非負を検証する"],
  "引数": {"value": "検査する値", "message": "エラーの内容"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"invalid_argument": "値が負、NaN、または無限大"}
}
*/
void require_finite_nonnegative(const double value, const char* message) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(message);
}

/*
{
  "責務": {"log_prior": "事前確率の対数を返す。事前確率0は負の無限大にする"},
  "処理": ["0なら負の無限大を返す", "正なら対数を返す"],
  "引数": {"prior": "0以上の有限の事前確率"},
  "戻り値": {"logit": "対数事前確率"},
  "副作用": "なし",
  "エラー": {}
}
*/
double log_prior(const double prior) {
    if (prior == 0.0)
        return -std::numeric_limits<double>::infinity();
    return std::log(prior);
}

/*
{
  "責務": {"max_visits_of": "子の訪問回数の最大値を返す"},
  "処理": ["各子の訪問回数の最大を取る"],
  "引数": {"children": "子ノードの統計"},
  "戻り値": {"max": "訪問回数の最大値（子が無ければ0）"},
  "副作用": "なし",
  "エラー": {}
}
*/
std::size_t max_visits_of(std::span<const ChildStats> children) {
    std::size_t max = 0;
    for (const auto& child : children)
        max = std::max<std::size_t>(max, child.visits);
    return max;
}

/*
{
  "責務": {"validate_config": "根ノードの探索設定が有効かを確かめる"},
  "処理": [
    "予算と候補数が1以上で、候補数が予算以下か確かめる",
    "c_visit と c_scale が0以上の有限値か確かめる"
  ],
  "引数": {"config": "検査する設定"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"invalid_argument": "設定が範囲外"}
}
*/
void validate_config(const GumbelRootConfig& config) {
    if (config.budget == 0)
        throw std::invalid_argument("gumbel budget must be at least 1");
    if (config.max_considered == 0)
        throw std::invalid_argument("gumbel max_considered must be at least 1");
    if (config.max_considered > config.budget)
        throw std::invalid_argument("gumbel max_considered must not exceed budget");
    require_finite_nonnegative(config.c_visit, "gumbel c_visit must be finite and non-negative");
    require_finite_nonnegative(config.c_scale, "gumbel c_scale must be finite and non-negative");
}

/*
{
  "責務": {"next_remaining": "Sequential Halving で次の段階に残す候補数を返す"},
  "処理": ["ceil(k / 2) を求める", "1未満にならないようにする"],
  "引数": {"count": "今の候補数 k"},
  "戻り値": {"next": "次の候補数（1以上）"},
  "副作用": "なし",
  "エラー": {}
}
*/
std::size_t next_remaining(const std::size_t count) {
    return std::max<std::size_t>(1, (count + 1) / 2);
}

/*
{
  "責務": {"sigma_scale": "completed Q を σ へ変換する係数 (c_visit + 最大訪問数) × c_scale を返す"},
  "処理": ["訪問数の補正 c_visit + 最大訪問数を求める", "c_scale を掛ける"],
  "引数": {"config": "係数を持つ設定", "max_visits": "子の訪問回数の最大値"},
  "戻り値": {"scale": "σ の倍率"},
  "副作用": "なし",
  "エラー": {}
}
*/
double sigma_scale(const GumbelRootConfig& config, const std::size_t max_visits) {
    return (config.c_visit + static_cast<double>(max_visits)) * config.c_scale;
}

/*
{
  "責務": {"halving_scores": "残っている候補ごとに g + log 事前確率 + σ(completed Q) を求める"},
  "処理": ["completed Q と最大訪問数から σ の倍率を求める", "候補ごとにスコアを足し合わせる"],
  "引数": {
    "children": "子ノードの統計",
    "candidates": "残っている候補の行動",
    "gumbel": "行動ごとのGumbel雑音",
    "root_value": "根の価値",
    "config": "係数を持つ設定"
  },
  "戻り値": {"scores": "候補の順に並んだスコア"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "根の価値が非有限、または事前確率が不正"}
}
*/
std::vector<double> halving_scores(std::span<const ChildStats> children, const std::vector<std::size_t>& candidates,
                                   std::span<const double> gumbel, const double root_value,
                                   const GumbelRootConfig& config) {
    const auto q = completed_q(children, root_value);
    const double scale = sigma_scale(config, max_visits_of(children));
    std::vector<double> scores;
    scores.reserve(candidates.size());
    for (const std::size_t action : candidates)
        scores.push_back(log_prior(children[action].prior) + gumbel[action] + scale * q[action]);
    return scores;
}

} // namespace

double gumbel_from_uniform(const double uniform) {
    if (!std::isfinite(uniform) || uniform <= 0.0 || uniform >= 1.0)
        throw std::invalid_argument("gumbel uniform must be in the open interval (0, 1)");
    return -std::log(-std::log(uniform));
}

std::vector<std::size_t> gumbel_top_k(std::span<const double> logits, std::span<const double> gumbel,
                                      const std::size_t k) {
    if (logits.size() != gumbel.size())
        throw std::invalid_argument("gumbel_top_k logits and gumbel must have the same length");
    if (k > logits.size())
        throw std::invalid_argument("gumbel_top_k k must not exceed the number of actions");
    for (std::size_t i = 0; i < logits.size(); ++i) {
        if (std::isnan(logits[i]))
            throw std::invalid_argument("gumbel_top_k logits must not be NaN");
        require_finite(gumbel[i], "gumbel noise must be finite");
    }

    std::vector<std::size_t> order(logits.size());
    for (std::size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    // 同点は先の添字を優先するため、安定ソートを使う。
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return logits[a] + gumbel[a] > logits[b] + gumbel[b]; });
    order.resize(k);
    return order;
}

std::vector<double> completed_q(std::span<const ChildStats> children, const double root_value) {
    require_finite(root_value, "root value must be finite");
    double total_prior = 0.0;
    for (const auto& child : children) {
        require_finite_nonnegative(child.prior, "prior must be finite and non-negative");
        total_prior += child.prior;
    }

    // 訪問済みの行動について、正規化した事前確率で重み付けした平均 Q を求める。
    double total_visits = 0.0;
    double visited_prior = 0.0;
    double weighted_q = 0.0;
    for (const auto& child : children) {
        if (child.visits == 0)
            continue;
        const double probability = total_prior > 0.0 ? child.prior / total_prior : 0.0;
        total_visits += static_cast<double>(child.visits);
        visited_prior += probability;
        weighted_q += probability * child.mean_value();
    }
    // 訪問済みの重みが0なら、根の価値で代用する。
    const double visited_mean = visited_prior > 0.0 ? weighted_q / visited_prior : root_value;
    const double mixed_value =
        total_visits > 0.0 ? (root_value + total_visits * visited_mean) / (total_visits + 1.0) : root_value;

    std::vector<double> q;
    q.reserve(children.size());
    for (const auto& child : children)
        q.push_back(child.visits == 0 ? mixed_value : child.mean_value());
    return q;
}

std::vector<double> improved_policy(std::span<const ChildStats> children, const double root_value,
                                    const GumbelRootConfig& config) {
    require_finite_nonnegative(config.c_visit, "gumbel c_visit must be finite and non-negative");
    require_finite_nonnegative(config.c_scale, "gumbel c_scale must be finite and non-negative");
    const auto q = completed_q(children, root_value);
    const double scale = sigma_scale(config, max_visits_of(children));

    std::vector<double> logits;
    logits.reserve(children.size());
    double max_logit = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < children.size(); ++i) {
        logits.push_back(log_prior(children[i].prior) + scale * q[i]);
        max_logit = std::max(max_logit, logits.back());
    }
    if (!std::isfinite(max_logit))
        throw std::invalid_argument("improved policy needs at least one positive prior");

    // 数値の桁あふれを避けるため、最大値を引いてから指数を取る。
    std::vector<double> policy;
    policy.reserve(children.size());
    double sum = 0.0;
    for (const double logit : logits) {
        const double weight = std::isfinite(logit) ? std::exp(logit - max_logit) : 0.0;
        policy.push_back(weight);
        sum += weight;
    }
    for (double& probability : policy)
        probability /= sum;
    return policy;
}

std::vector<HalvingPhase> halving_plan(const std::size_t considered, const std::size_t budget) {
    if (considered == 0)
        throw std::invalid_argument("halving_plan considered must be at least 1");

    // 候補数が1になるまでの段階数 P = ceil(log2 m) を求める。
    std::size_t phase_count = 0;
    for (std::size_t count = considered; count > 1; count = next_remaining(count))
        ++phase_count;

    std::vector<HalvingPhase> phases;
    std::size_t total = 0;
    std::size_t count = considered;
    for (std::size_t phase = 0; phase < phase_count; ++phase) {
        const std::size_t visits = std::max<std::size_t>(1, budget / (phase_count * count));
        phases.push_back(HalvingPhase{count, visits});
        total += count * visits;
        count = next_remaining(count);
    }
    if (total > budget)
        throw std::invalid_argument("halving_plan needs more simulations than the budget");
    return phases;
}

GumbelRootResult run_gumbel_root(std::span<const double> priors, std::span<const double> gumbel,
                                 const double root_value, const GumbelRootConfig& config,
                                 const std::function<double(std::size_t)>& simulate) {
    validate_config(config);
    if (priors.empty())
        throw std::invalid_argument("gumbel root needs at least one action");
    if (priors.size() != gumbel.size())
        throw std::invalid_argument("gumbel root priors and gumbel must have the same length");
    require_finite(root_value, "root value must be finite");
    if (!simulate)
        throw std::invalid_argument("gumbel root needs a simulate function");

    std::vector<ChildStats> children(priors.size());
    std::vector<double> logits(priors.size());
    std::size_t positive_count = 0;
    for (std::size_t i = 0; i < priors.size(); ++i) {
        require_finite_nonnegative(priors[i], "prior must be finite and non-negative");
        children[i].prior = priors[i];
        logits[i] = log_prior(priors[i]);
        if (priors[i] > 0.0)
            ++positive_count;
    }
    if (positive_count == 0)
        throw std::invalid_argument("gumbel root needs at least one positive prior");

    // 事前確率が0の行動は候補にしない。
    const std::size_t considered = std::min(config.max_considered, positive_count);
    std::vector<std::size_t> candidates = gumbel_top_k(logits, gumbel, considered);

    GumbelRootResult result;
    for (const HalvingPhase& phase : halving_plan(considered, config.budget)) {
        // 段階の候補は、現在の残りの数と一致している。
        for (const std::size_t action : candidates) {
            for (std::size_t visit = 0; visit < phase.visits_per_candidate; ++visit) {
                backup(children[action], simulate(action));
                ++result.simulations_used;
            }
        }
        if (candidates.size() > 1) {
            const auto scores = halving_scores(children, candidates, gumbel, root_value, config);
            std::vector<std::size_t> order(candidates.size());
            for (std::size_t i = 0; i < order.size(); ++i)
                order[i] = i;
            // 同点は先に並んだ候補を残す。
            std::stable_sort(order.begin(), order.end(),
                             [&](std::size_t a, std::size_t b) { return scores[a] > scores[b]; });
            std::vector<std::size_t> survivors;
            const std::size_t keep = next_remaining(candidates.size());
            for (std::size_t i = 0; i < keep; ++i)
                survivors.push_back(candidates[order[i]]);
            candidates = std::move(survivors);
        }
    }

    result.action = candidates.front();
    result.children = children;
    result.improved_policy = improved_policy(children, root_value, config);
    return result;
}

} // namespace kadoka::tree_strategy
