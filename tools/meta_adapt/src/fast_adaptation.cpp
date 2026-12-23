#include "kadoka/meta_adapt/fast_adaptation.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::shogi::meta_adapt {

namespace {

/*
{
  "責務": { "require_prior": "事前分布の α・β が 1 以上の有限値であることを確かめる" },
  "引数": { "prior": "確かめる事前分布" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "α・β が 1 未満、または非有限のとき" }
}
*/
void require_prior(const thompson::BetaPosterior& prior) {
    if (!std::isfinite(prior.alpha) || !std::isfinite(prior.beta) || prior.alpha < 1.0 || prior.beta < 1.0)
        throw std::invalid_argument("prior alpha and beta must be finite and >= 1");
}

/*
{
  "責務": { "require_non_negative": "値が負でなく有限であることを確かめる" },
  "引数": { "value": "確かめる値", "name": "エラーに出す名前" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "値が負、または非有限のとき" }
}
*/
void require_non_negative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(name);
}

} // namespace

std::uint64_t EpisodeTally::total() const noexcept {
    return static_cast<std::uint64_t>(wins) + draws + losses;
}

double AdaptationPlan::total_update() const noexcept {
    return static_cast<double>(steps) * step_size * static_cast<double>(direction);
}

thompson::BetaPosterior posterior_of(const EpisodeTally& tally, const thompson::BetaPosterior& prior) {
    require_prior(prior);
    // 引き分けは 0.5 勝 0.5 敗として数える（ThompsonSelector::update と同じ規則）。
    const double half_draws = 0.5 * static_cast<double>(tally.draws);
    thompson::BetaPosterior posterior;
    posterior.alpha = prior.alpha + static_cast<double>(tally.wins) + half_draws;
    posterior.beta = prior.beta + static_cast<double>(tally.losses) + half_draws;
    posterior.trials = tally.total();
    return posterior;
}

double confidence_of(std::uint64_t episodes, double prior_strength) {
    if (!std::isfinite(prior_strength) || prior_strength <= 0.0)
        throw std::invalid_argument("prior_strength must be finite and > 0");
    const double n = static_cast<double>(episodes);
    return n / (n + prior_strength);
}

AdaptationPlan plan_adaptation(const EpisodeTally& tally, const AdaptationLimits& limits) {
    require_non_negative(limits.max_step_size, "max_step_size must be finite and >= 0");
    require_prior(limits.prior);
    if (!std::isfinite(limits.prior_strength) || limits.prior_strength <= 0.0)
        throw std::invalid_argument("prior_strength must be finite and > 0");

    const thompson::BetaPosterior posterior = posterior_of(tally, limits.prior);
    const std::uint64_t episodes = tally.total();

    AdaptationPlan plan;
    plan.posterior_mean = posterior.mean();
    plan.confidence = confidence_of(episodes, limits.prior_strength);
    if (episodes == 0)
        return plan; // 局数 0 では根拠がないので適応しない。

    // 平均の 0.5 からの離れを 2 倍して [0,1] に収め、信頼度を掛けて適応の強さとする。
    const double deviation = std::min(1.0, 2.0 * std::fabs(plan.posterior_mean - 0.5));
    const double strength = deviation * plan.confidence;

    plan.steps = static_cast<std::uint32_t>(std::min<std::uint64_t>(limits.max_steps, episodes));
    plan.step_size = limits.max_step_size * strength;
    plan.direction = plan.posterior_mean > 0.5 ? 1 : (plan.posterior_mean < 0.5 ? -1 : 0);
    if (plan.direction == 0)
        plan.step_size = 0.0; // 平均が 0.5 のときは向きが定まらないので変えない。
    return plan;
}

ImprovementVerdict judge_improvement(const EpisodeTally& before, const EpisodeTally& after,
                                     const ImprovementRule& rule) {
    require_non_negative(rule.min_gain, "min_gain must be finite and >= 0");
    const thompson::BetaPosterior before_post = posterior_of(before, rule.prior);
    const thompson::BetaPosterior after_post = posterior_of(after, rule.prior);

    ImprovementVerdict verdict;
    verdict.gain = after_post.mean() - before_post.mean();
    if (after.total() < rule.min_eval_episodes) {
        verdict.reason = JudgeReason::kTooFewEpisodes;
        return verdict;
    }
    if (verdict.gain < rule.min_gain) {
        verdict.reason = JudgeReason::kNoGain;
        return verdict;
    }
    verdict.accepted = true;
    verdict.reason = JudgeReason::kAccepted;
    return verdict;
}

} // namespace kadoka::shogi::meta_adapt
