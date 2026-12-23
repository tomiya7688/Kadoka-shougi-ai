#include "kadoka/meta_adapt/fast_adaptation.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>

/*
{
  "責務": { "check": "条件が false ならテストを失敗させる" },
  "処理": ["失敗理由を runtime_error で通知する"],
  "引数": { "condition": "検証条件", "message": "失敗理由" },
  "戻り値": { "value": "なし" }
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "near": "2 つの実数がほぼ等しいことを確かめる" },
  "処理": ["差の絶対値が 1e-9 以下か調べる"],
  "引数": { "a": "比較値", "b": "期待値", "message": "失敗理由" },
  "戻り値": { "value": "なし" }
}
*/
void near(const double a, const double b, const char* message) {
    check(std::fabs(a - b) <= 1e-9, message);
}

/*
{
  "責務": { "expect_throw": "不正な入力が invalid_argument で拒否されることを検証する" },
  "処理": ["関数を呼び、invalid_argument が出ることを確認する"],
  "引数": { "fn": "呼び出す関数", "message": "失敗理由" },
  "戻り値": { "value": "なし" }
}
*/
template <typename Fn> void expect_throw(Fn fn, const char* message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "main": "事後推定・信頼度・適応計画・上限・改善判定と入力検証を検査する" },
  "処理": [
    "引き分けを 0.5 勝で数えた事後分布を確かめる",
    "信頼度が局数で単調に増え、0 局で 0 になることを確かめる",
    "0 局では適応しないことを確かめる",
    "少数対局の適応量を式の値と比べる",
    "大量の対局でも step 数と総更新量が上限を超えないことを確かめる",
    "負け越しの向きが -1 になることを確かめる",
    "改善判定の 3 分岐（局数不足・改善不足・採用）を確かめる",
    "不正な設定が拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": { "code": "0 は成功" }
}
*/
int main() {
    using kadoka::shogi::meta_adapt::AdaptationLimits;
    using kadoka::shogi::meta_adapt::confidence_of;
    using kadoka::shogi::meta_adapt::EpisodeTally;
    using kadoka::shogi::meta_adapt::ImprovementRule;
    using kadoka::shogi::meta_adapt::judge_improvement;
    using kadoka::shogi::meta_adapt::JudgeReason;
    using kadoka::shogi::meta_adapt::plan_adaptation;
    using kadoka::shogi::meta_adapt::posterior_of;
    namespace thompson = kadoka::shogi::thompson;

    // 1. 事後分布: Beta(1,1) に 3 勝 1 分 1 敗を足すと α=4.5, β=2.5, trials=5。
    {
        const EpisodeTally tally{3, 1, 1};
        const thompson::BetaPosterior post = posterior_of(tally, thompson::BetaPosterior{});
        near(post.alpha, 4.5, "alpha of posterior");
        near(post.beta, 2.5, "beta of posterior");
        check(post.trials == 5, "trials of posterior");
        near(post.mean(), 4.5 / 7.0, "mean of posterior");
    }

    // 2. 信頼度: 0 局で 0、局数 8 で prior_strength=8 なら 0.5、増えると単調に増える。
    {
        near(confidence_of(0, 8.0), 0.0, "confidence at 0 episodes");
        near(confidence_of(8, 8.0), 0.5, "confidence at 8 episodes");
        check(confidence_of(3, 8.0) < confidence_of(4, 8.0), "confidence must be monotone");
        check(confidence_of(1000000, 8.0) < 1.0, "confidence must stay below 1");
    }

    // 3. 0 局では適応しない。
    {
        const AdaptationLimits limits{};
        const auto plan = plan_adaptation(EpisodeTally{0, 0, 0}, limits);
        check(plan.steps == 0, "zero episodes must not adapt (steps)");
        near(plan.step_size, 0.0, "zero episodes must not adapt (step_size)");
        near(plan.total_update(), 0.0, "zero episodes must not adapt (total)");
    }

    // 4. 3 勝 0 敗: step 数は 3、平均は 4/5、強さ = 2*(0.8-0.5) * 3/11、step_size = 0.05 * 強さ。
    {
        const AdaptationLimits limits{};
        const auto plan = plan_adaptation(EpisodeTally{3, 0, 0}, limits);
        check(plan.steps == 3, "steps for 3 episodes");
        check(plan.direction == 1, "direction for wins");
        near(plan.posterior_mean, 0.8, "posterior mean for 3 wins");
        const double strength = 2.0 * (0.8 - 0.5) * (3.0 / 11.0);
        near(plan.step_size, 0.05 * strength, "step size for 3 wins");
        near(plan.total_update(), 3.0 * 0.05 * strength, "total update for 3 wins");
    }

    // 5. 上限: 100 勝しても step 数は max_steps、総更新量は max_steps*max_step_size 以下。
    {
        const AdaptationLimits limits{};
        const auto plan = plan_adaptation(EpisodeTally{100, 0, 0}, limits);
        check(plan.steps == limits.max_steps, "steps must be capped at max_steps");
        check(plan.step_size <= limits.max_step_size, "step size must be capped");
        check(std::fabs(plan.total_update()) <= static_cast<double>(limits.max_steps) * limits.max_step_size + 1e-12,
              "total update must be capped");
    }

    // 6. 負け越しは向き -1。引き分けだけは向き 0 で更新しない。
    {
        const AdaptationLimits limits{};
        const auto lose = plan_adaptation(EpisodeTally{0, 0, 4}, limits);
        check(lose.direction == -1, "direction for losses");
        check(lose.total_update() < 0.0, "losses must give a negative update");
        const auto even = plan_adaptation(EpisodeTally{2, 0, 2}, limits);
        check(even.direction == 0, "even results must not move");
        near(even.total_update(), 0.0, "even results total update");
    }

    // 7. 改善判定: 局数不足は不採用、改善不足は不採用、十分な改善は採用。
    {
        const ImprovementRule rule{};
        const auto few = judge_improvement(EpisodeTally{0, 0, 0}, EpisodeTally{5, 0, 4}, rule);
        check(!few.accepted && few.reason == JudgeReason::kTooFewEpisodes,
              "too few evaluation episodes must be rejected");

        const auto flat = judge_improvement(EpisodeTally{5, 0, 5}, EpisodeTally{5, 0, 5}, rule);
        check(!flat.accepted && flat.reason == JudgeReason::kNoGain, "no gain must be rejected");
        near(flat.gain, 0.0, "gain when unchanged");

        const auto better = judge_improvement(EpisodeTally{2, 0, 8}, EpisodeTally{9, 0, 1}, rule);
        check(better.accepted && better.reason == JudgeReason::kAccepted, "clear gain must be accepted");
        check(better.gain >= rule.min_gain, "accepted gain must reach min_gain");
    }

    // 8. 不正な設定は拒否される。
    {
        AdaptationLimits bad_step{};
        bad_step.max_step_size = -0.1;
        expect_throw([&] { (void)plan_adaptation(EpisodeTally{1, 0, 0}, bad_step); },
                     "negative max_step_size must be rejected");

        AdaptationLimits bad_strength{};
        bad_strength.prior_strength = 0.0;
        expect_throw([&] { (void)plan_adaptation(EpisodeTally{1, 0, 0}, bad_strength); },
                     "zero prior_strength must be rejected");

        AdaptationLimits bad_prior{};
        bad_prior.prior.alpha = 0.5;
        expect_throw([&] { (void)plan_adaptation(EpisodeTally{1, 0, 0}, bad_prior); },
                     "prior alpha below 1 must be rejected");

        expect_throw([] { (void)confidence_of(1, std::numeric_limits<double>::quiet_NaN()); },
                     "NaN prior_strength must be rejected");

        ImprovementRule bad_rule{};
        bad_rule.min_gain = -0.01;
        expect_throw([&] { (void)judge_improvement(EpisodeTally{}, EpisodeTally{1, 0, 0}, bad_rule); },
                     "negative min_gain must be rejected");
    }

    std::cout << "kadoka_meta_adapt_test: ok\n";
    return 0;
}
