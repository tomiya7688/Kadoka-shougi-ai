#include "kadoka/gumbel_search/gumbel_search.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::gumbel_search::completed_q;
using kadoka::gumbel_search::gumbel_top_k;
using kadoka::gumbel_search::GumbelConfig;
using kadoka::gumbel_search::sample_gumbels;
using kadoka::gumbel_search::sequential_halving;
using kadoka::gumbel_search::sigma;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": [
    "1: 条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "require_throws_invalid: 関数が invalid_argument を送出することを確かめる",
  "処理": [
    "1: 関数を呼び、invalid_argument が出なければ失敗にする"
  ],
  "引数": {
    "body": "呼び出す処理",
    "message": "失敗理由"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "送出されなければ runtime_error"
} */
void require_throws_invalid(const std::function<void()>& body, const std::string& message) {
    try {
        body();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "test_sample_gumbels_is_deterministic_and_has_euler_mean: 同じ seed で同じ列になり、平均が Euler 定数に近いことを確かめる",
  "処理": [
    "1: 同じ seed の2列が一致するか確かめる",
    "2: 10万個の平均が Euler 定数 0.5772 に近いか確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_sample_gumbels_is_deterministic_and_has_euler_mean() {
    std::mt19937_64 first(42);
    std::mt19937_64 second(42);
    const auto a = sample_gumbels(5, first);
    const auto b = sample_gumbels(5, second);
    require(a == b, "same seed must give the same gumbel values");

    std::mt19937_64 rng(7);
    const auto large = sample_gumbels(100000, rng);
    double sum = 0.0;
    for (const double g : large) {
        require(std::isfinite(g), "gumbel value must be finite");
        sum += g;
    }
    const double mean = sum / static_cast<double>(large.size());
    require(std::abs(mean - 0.5772156649) < 0.02, "gumbel mean must be close to the Euler constant");
}

/* {
  "責務": "test_top_k_orders_by_score_and_breaks_ties_by_index: top-k の順序・同点の扱い・k の丸めを確かめる",
  "処理": [
    "1: gumbel=0 で logits の降順に並ぶか確かめる",
    "2: 同点は添字の小さい方が先になるか確かめる",
    "3: k が行動数を超えたら行動数に丸まるか確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_top_k_orders_by_score_and_breaks_ties_by_index() {
    const std::vector<double> logits{0.1, 0.5, 0.3};
    const std::vector<double> zeros(3, 0.0);
    const auto top = gumbel_top_k(logits, zeros, 2);
    require(top == (std::vector<std::size_t>{1, 2}), "top-2 must be ordered by descending score");

    const std::vector<double> tie{0.2, 0.2, 0.2};
    const std::vector<double> tie_gumbel(3, 0.0);
    require(gumbel_top_k(tie, tie_gumbel, 2) == (std::vector<std::size_t>{0, 1}), "ties must prefer the smaller index");

    require(gumbel_top_k(logits, zeros, 10).size() == 3, "k beyond the action count must be clamped");
    require(gumbel_top_k(logits, zeros, 0).empty(), "k = 0 must give an empty list");
}

/* {
  "責務": "test_gumbel_top1_matches_softmax_frequency: Gumbel-max により k=1 の選択頻度が softmax に近いことを確かめる",
  "処理": [
    "1: logits から softmax の確率を計算する",
    "2: 2万回サンプリングし、各行動の選択頻度が確率に近いか確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "差が許容を超えたらruntime_error"
} */
void test_gumbel_top1_matches_softmax_frequency() {
    const std::vector<double> logits{0.0, 1.0, 2.0};
    double denom = 0.0;
    for (const double l : logits)
        denom += std::exp(l);
    std::vector<double> expected;
    for (const double l : logits)
        expected.push_back(std::exp(l) / denom);

    std::mt19937_64 rng(2024);
    std::vector<int> hits(3, 0);
    const int trials = 20000;
    for (int t = 0; t < trials; ++t) {
        const auto gumbels = sample_gumbels(3, rng);
        hits[gumbel_top_k(logits, gumbels, 1).front()] += 1;
    }
    for (std::size_t i = 0; i < 3; ++i) {
        const double freq = static_cast<double>(hits[i]) / trials;
        require(std::abs(freq - expected[i]) < 0.02, "gumbel top-1 frequency must match softmax");
    }
}

/* {
  "責務": "test_completed_q_uses_mixed_value_for_unvisited: 未訪問の行動に混合価値 v_mix が入るか確かめる",
  "処理": [
    "1: 一様な logits で、訪問済みの q と v_mix の手計算値を比べる",
    "2: 訪問が無ければ全行動が root_value になるか確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_completed_q_uses_mixed_value_for_unvisited() {
    // π = (0.5, 0.5)、N = 2、Σπ(訪問済み) = 0.5、Σπq = 0.2 なので v_mix = (0 + 2 * 0.2 / 0.5) / 3。
    const std::vector<double> logits{0.0, 0.0};
    const std::vector<std::uint32_t> visits{2, 0};
    const std::vector<double> q{0.4, 0.0};
    const auto completed = completed_q(logits, visits, q, 0.0);
    require(std::abs(completed[0] - 0.4) < 1e-12, "visited action must keep its q");
    require(std::abs(completed[1] - (0.8 / 3.0)) < 1e-12, "unvisited action must get v_mix");

    const std::vector<std::uint32_t> none{0, 0};
    const auto fallback = completed_q(logits, none, q, 0.25);
    require(fallback[0] == 0.25 && fallback[1] == 0.25, "no visits must give root_value everywhere");
}

/* {
  "責務": "test_sigma_scales_with_visits: sigma が (c_visit + max_visits) * c_scale * q の式どおりか確かめる",
  "処理": [
    "1: c_visit=50、c_scale=0.5、max_visits=4、q=1 で 27 になるか確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_sigma_scales_with_visits() {
    const GumbelConfig config{50.0, 0.5};
    require(std::abs(sigma(1.0, 4, config) - 27.0) < 1e-12, "sigma must follow the formula");
}

/* {
  "責務": "test_halving_selects_best_action_within_budget: 最良の行動が予算内で残り、使用回数が予算以下になるか確かめる",
  "処理": [
    "1: 4候補・予算32で評価し、最良の行動 2 が選ばれるか確かめる",
    "2: 使用回数が32以下で、訪問回数の合計と一致するか確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_halving_selects_best_action_within_budget() {
    const std::vector<double> logits{0.0, 0.0, 0.0, 0.0};
    const std::vector<double> gumbels(4, 0.0);
    const GumbelConfig config;
    const auto evaluate = [](std::size_t action) { return action == 2 ? 1.0 : -1.0; };

    const auto result = sequential_halving(logits, gumbels, 0.0, 32, 4, config, evaluate);
    require(result.action == 2, "best action must survive halving");
    require(result.simulations_used <= 32, "simulations must not exceed the budget");
    std::size_t total_visits = 0;
    for (const auto v : result.visits)
        total_visits += v;
    require(total_visits == result.simulations_used, "visit total must equal simulations used");
    require(result.q_values[2] > 0.0, "best action must have a positive mean q");
}

/* {
  "責務": "test_halving_single_candidate_uses_no_simulation: 候補が1つなら評価せず、その行動を返すか確かめる",
  "処理": [
    "1: top_k=1 で評価回数が0になるか確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_halving_single_candidate_uses_no_simulation() {
    const std::vector<double> logits{0.1, 0.9};
    const std::vector<double> gumbels(2, 0.0);
    int calls = 0;
    const auto result = sequential_halving(logits, gumbels, 0.0, 10, 1, GumbelConfig{}, [&calls](std::size_t) {
        ++calls;
        return 0.0;
    });
    require(result.action == 1, "the top logit must be chosen with one candidate");
    require(calls == 0 && result.simulations_used == 0, "one candidate must not evaluate");
}

/* {
  "責務": "test_halving_stops_when_budget_runs_out: 予算が候補数より少なくても予算を超えずに行動を返すか確かめる",
  "処理": [
    "1: 4候補・予算3で評価回数が3以下か確かめる",
    "2: 返す行動が候補内か確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_halving_stops_when_budget_runs_out() {
    const std::vector<double> logits{0.0, 0.0, 0.0, 0.0};
    const std::vector<double> gumbels(4, 0.0);
    int calls = 0;
    const auto result = sequential_halving(logits, gumbels, 0.0, 3, 4, GumbelConfig{}, [&calls](std::size_t) {
        ++calls;
        return 0.5;
    });
    require(calls <= 3 && result.simulations_used == static_cast<std::size_t>(calls),
            "evaluations must not exceed budget");
    require(result.action < 4, "returned action must be a valid index");
}

/* {
  "責務": "test_invalid_inputs_are_rejected: 不正な入力と評価値の非有限を invalid_argument で拒否するか確かめる",
  "処理": [
    "1: 長さ不一致・非有限の logits・k=0 を拒否するか確かめる",
    "2: 評価関数が NaN を返したら拒否するか確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければruntime_error"
} */
void test_invalid_inputs_are_rejected() {
    const std::vector<double> logits{0.0, 1.0};
    const std::vector<double> one{0.0};
    const std::vector<double> bad{0.0, std::nan("")};
    const std::vector<double> zeros(2, 0.0);
    require_throws_invalid([&] { static_cast<void>(gumbel_top_k(logits, one, 1)); }, "size mismatch must be rejected");
    require_throws_invalid([&] { static_cast<void>(gumbel_top_k(bad, zeros, 1)); },
                           "non-finite logits must be rejected");
    require_throws_invalid(
        [&] {
            static_cast<void>(
                sequential_halving(logits, zeros, 0.0, 4, 0, GumbelConfig{}, [](std::size_t) { return 0.0; }));
        },
        "top_k = 0 must be rejected");
    require_throws_invalid(
        [&] {
            static_cast<void>(
                sequential_halving(logits, zeros, 0.0, 4, 2, GumbelConfig{}, [](std::size_t) { return std::nan(""); }));
        },
        "NaN evaluation must be rejected");
    require_throws_invalid([&] { static_cast<void>(sigma(1.0, 1, GumbelConfig{-1.0, 1.0})); },
                           "negative c_visit must be rejected");
}

} // namespace

int main() {
    try {
        test_sample_gumbels_is_deterministic_and_has_euler_mean();
        test_top_k_orders_by_score_and_breaks_ties_by_index();
        test_gumbel_top1_matches_softmax_frequency();
        test_completed_q_uses_mixed_value_for_unvisited();
        test_sigma_scales_with_visits();
        test_halving_selects_best_action_within_budget();
        test_halving_single_candidate_uses_no_simulation();
        test_halving_stops_when_budget_runs_out();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "gumbel_search_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "gumbel_search_test passed\n";
    return 0;
}
