#include "kadoka/tree_strategy/gumbel_root.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::tree_strategy::backup;
using kadoka::tree_strategy::ChildStats;
using kadoka::tree_strategy::completed_q;
using kadoka::tree_strategy::gumbel_from_uniform;
using kadoka::tree_strategy::gumbel_top_k;
using kadoka::tree_strategy::GumbelRootConfig;
using kadoka::tree_strategy::halving_plan;
using kadoka::tree_strategy::improved_policy;
using kadoka::tree_strategy::run_gumbel_root;

/*
{
  "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "期待条件が偽"}
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {"near": "2つの浮動小数が許容誤差内で等しいかを確かめる"},
  "処理": ["差の絶対値を許容誤差と比べる"],
  "引数": {"a": "比較する値", "b": "比較する値", "tolerance": "許容誤差"},
  "戻り値": {"equal": "許容誤差内なら真"},
  "副作用": "なし",
  "エラー": {}
}
*/
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": {"test_gumbel_from_uniform_range": "Gumbel雑音の値と開区間外の拒否を確かめる"},
  "処理": ["u=0.5 の値を確かめる", "0, 1, NaN を拒否するか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_gumbel_from_uniform_range() {
    // -log(-log(0.5)) = log(log 2) の値と一致するはず。
    require(near(gumbel_from_uniform(0.5), -std::log(-std::log(0.5))), "gumbel value at 0.5");
    bool rejected = true;
    for (const double bad : {0.0, 1.0, -0.1, 1.5, std::numeric_limits<double>::quiet_NaN()}) {
        try {
            (void)gumbel_from_uniform(bad);
            rejected = false;
        } catch (const std::invalid_argument&) {
        }
    }
    require(rejected, "uniform outside (0,1) must be rejected");
}

/*
{
  "責務": {"test_top_k_uses_gumbel_and_ties": "Gumbel-Top-kが logits + 雑音の大きい順に選び、同点は先を選ぶことを確かめる"},
  "処理": ["雑音で順位が決まることを確かめる", "同点は添字の小さい方を選ぶことを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_top_k_uses_gumbel_and_ties() {
    const std::vector<double> logits{0.0, 0.0, 0.0};
    const std::vector<double> gumbel{0.1, 0.5, 0.2};
    const auto top = gumbel_top_k(logits, gumbel, 2);
    require(top.size() == 2 && top[0] == 1 && top[1] == 2, "top-2 must follow gumbel order");

    const std::vector<double> zero{0.0, 0.0, 0.0};
    const auto tied = gumbel_top_k(logits, zero, 3);
    require(tied[0] == 0 && tied[1] == 1 && tied[2] == 2, "ties must keep the earlier index");
}

/*
{
  "責務": {"test_halving_plan_budget": "段階の候補数と訪問回数が予算内で計画されることを確かめる"},
  "処理": ["m=8, n=64 の段階を確かめる", "候補1つなら段階が無いことを確かめる", "予算不足を拒否するか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_halving_plan_budget() {
    // P = 3。8→4→2 の候補数で、訪問は 64/(3*8)=2、64/(3*4)=5、64/(3*2)=10。
    const auto phases = halving_plan(8, 64);
    require(phases.size() == 3, "8 candidates need 3 phases");
    require(phases[0].remaining == 8 && phases[0].visits_per_candidate == 2, "phase 0");
    require(phases[1].remaining == 4 && phases[1].visits_per_candidate == 5, "phase 1");
    require(phases[2].remaining == 2 && phases[2].visits_per_candidate == 10, "phase 2");

    require(halving_plan(1, 5).empty(), "a single candidate needs no phase");

    bool rejected = false;
    try {
        (void)halving_plan(16, 16);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a plan that exceeds the budget must be rejected");
}

/*
{
  "責務": {"test_completed_q_mixes_unvisited": "未訪問の子が混合価値で補われることを確かめる"},
  "処理": ["訪問済み1つ・未訪問1つの統計を作る", "混合価値 (0 + 2×0.5)/3 = 1/3 を確かめる", "訪問済みは平均価値のままか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_completed_q_mixes_unvisited() {
    std::vector<ChildStats> children(2);
    children[0].prior = 0.5;
    children[1].prior = 0.5;
    backup(children[0], 1.0);
    backup(children[0], 0.0);
    const auto q = completed_q(children, 0.0);
    require(near(q[0], 0.5), "visited child keeps its mean");
    require(near(q[1], 1.0 / 3.0), "unvisited child takes the mixed value");
}

/*
{
  "責務": {"test_improved_policy_shape": "改善方策が合計1で、価値の高い行動の確率が高く、係数0では事前確率に一致することを確かめる"},
  "処理": ["合計が1か確かめる", "価値の高い行動の確率が高いか確かめる", "c_scale=0 で事前確率の正規化に一致するか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_improved_policy_shape() {
    std::vector<ChildStats> children(3);
    children[0].prior = 0.2;
    children[1].prior = 0.3;
    children[2].prior = 0.5;
    for (int i = 0; i < 4; ++i)
        backup(children[1], 0.9);
    for (int i = 0; i < 4; ++i)
        backup(children[0], -0.5);

    GumbelRootConfig config;
    config.budget = 8;
    config.max_considered = 3;
    const auto policy = improved_policy(children, 0.0, config);
    double sum = 0.0;
    for (const double p : policy)
        sum += p;
    require(near(sum, 1.0, 1e-12), "improved policy must sum to 1");
    require(policy[1] > policy[0], "a higher completed Q must get a larger probability");

    config.c_scale = 0.0;
    const auto prior_only = improved_policy(children, 0.0, config);
    require(near(prior_only[0], 0.2) && near(prior_only[1], 0.3) && near(prior_only[2], 0.5),
            "with c_scale 0 the policy equals the normalized prior");
}

/*
{
  "責務": {"test_root_search_selects_best": "少ない予算でも真に良い行動を選び、予算を超えないことを確かめる"},
  "処理": [
    "4行動・予算64で探索し、真の価値が最大の行動1を選ぶか確かめる",
    "使った訪問数が予算と一致し、改善方策の最大も行動1にあるか確かめる",
    "予算8（低予算）でも行動1を選ぶか確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_root_search_selects_best() {
    const std::vector<double> truth{0.1, 0.9, 0.3, 0.2};
    const std::vector<double> priors{0.25, 0.25, 0.25, 0.25};
    const std::vector<double> zero_noise{0.0, 0.0, 0.0, 0.0};
    auto simulate = [&](std::size_t action) { return truth[action]; };

    GumbelRootConfig config;
    config.budget = 64;
    config.max_considered = 4;
    const auto result = run_gumbel_root(priors, zero_noise, 0.0, config, simulate);
    require(result.action == 1, "the best action must be selected with a large budget");
    require(result.simulations_used == 64, "all 64 simulations must be used");
    require(result.improved_policy[1] > result.improved_policy[0], "the best action must have the largest policy");

    config.budget = 8;
    const auto low = run_gumbel_root(priors, zero_noise, 0.0, config, simulate);
    require(low.action == 1, "the best action must be selected with a low budget");
    require(low.simulations_used <= 8, "a low budget must not be exceeded");
}

/*
{
  "責務": {"test_zero_prior_never_selected": "事前確率0の行動が候補にも訪問にもならないことを確かめる"},
  "処理": ["事前確率0の行動を含めて探索し、その行動が訪問されないことを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_zero_prior_never_selected() {
    const std::vector<double> priors{0.0, 0.5, 0.5};
    const std::vector<double> noise{100.0, 0.0, 0.0};
    bool zero_visited = false;
    auto simulate = [&](std::size_t action) {
        if (action == 0)
            zero_visited = true;
        return 0.0;
    };
    GumbelRootConfig config;
    config.budget = 8;
    config.max_considered = 3;
    const auto result = run_gumbel_root(priors, noise, 0.0, config, simulate);
    require(!zero_visited, "a zero-prior action must never be visited");
    require(result.action != 0 && result.children[0].visits == 0, "a zero-prior action must not be selected");
    require(result.improved_policy[0] == 0.0, "a zero-prior action must have zero policy");
}

/*
{
  "責務": {"test_bad_inputs_rejected": "不正な入力と設定を invalid_argument で拒否することを確かめる"},
  "処理": ["空の行動、長さ違い、負の事前確率、候補数が予算を超える設定、全て0の事前確率を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_bad_inputs_rejected() {
    auto simulate = [](std::size_t) { return 0.0; };
    GumbelRootConfig config;
    config.budget = 8;
    config.max_considered = 4;
    const std::vector<double> priors{0.5, 0.5};
    const std::vector<double> noise{0.0, 0.0};
    const std::vector<double> short_noise{0.0};
    const std::vector<double> negative{-0.5, 1.0};
    const std::vector<double> zeros{0.0, 0.0};

    auto rejects = [&](auto&& call) {
        try {
            call();
            return false;
        } catch (const std::invalid_argument&) {
            return true;
        }
    };
    require(rejects([&] { (void)run_gumbel_root({}, {}, 0.0, config, simulate); }), "empty actions");
    require(rejects([&] { (void)run_gumbel_root(priors, short_noise, 0.0, config, simulate); }), "length mismatch");
    require(rejects([&] { (void)run_gumbel_root(negative, noise, 0.0, config, simulate); }), "negative prior");
    require(rejects([&] { (void)run_gumbel_root(zeros, noise, 0.0, config, simulate); }), "all-zero priors");
    require(rejects([&] { (void)run_gumbel_root(priors, noise, std::nan(""), config, simulate); }), "NaN root value");

    GumbelRootConfig over = config;
    over.max_considered = 9;
    require(rejects([&] { (void)run_gumbel_root(priors, noise, 0.0, over, simulate); }),
            "max_considered above budget must be rejected");
    GumbelRootConfig bad_scale = config;
    bad_scale.c_scale = -1.0;
    require(rejects([&] { (void)run_gumbel_root(priors, noise, 0.0, bad_scale, simulate); }),
            "negative c_scale must be rejected");
}

} // namespace

int main() {
    try {
        test_gumbel_from_uniform_range();
        test_top_k_uses_gumbel_and_ties();
        test_halving_plan_budget();
        test_completed_q_mixes_unvisited();
        test_improved_policy_shape();
        test_root_search_selects_best();
        test_zero_prior_never_selected();
        test_bad_inputs_rejected();
    } catch (const std::exception& error) {
        std::cerr << "gumbel_root_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
