#include "kadoka/information_gain/information_gain_priority.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {

using kadoka::information_gain::CandidateStats;
using kadoka::information_gain::SearchConfig;
using kadoka::information_gain::StopReason;

/* {
  "責務": { "expect": "成立を期待する条件が偽なら、説明付きの例外でテストを失敗させる" },
  "引数": { "condition": "成立を期待する条件", "message": "失敗時の説明" },
  "戻り値": { "なし": "偽なら std::runtime_error を送出する" }
} */
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "near": "2つの実数が許容誤差の内で等しいかを調べる" },
  "引数": { "lhs": "一方の値", "rhs": "もう一方の値", "tolerance": "許容誤差" },
  "戻り値": { "result": "差の絶対値が許容誤差以下ならtrue" }
} */
bool near(double lhs, double rhs, double tolerance) {
    return std::abs(lhs - rhs) <= tolerance;
}

/* {
  "責務": { "make_stats": "平均・分散・訪問数・計算費用を指定して候補の統計を作る" },
  "引数": { "mean": "平均", "variance": "分散", "visits": "訪問数", "cost": "計算費用" },
  "戻り値": { "stats": "作った候補の統計" }
} */
CandidateStats make_stats(double mean, double variance, std::size_t visits, double cost = 1.0) {
    CandidateStats stats;
    stats.mean = mean;
    stats.variance = variance;
    stats.visits = visits;
    stats.cost = cost;
    return stats;
}

/* {
  "責務": { "test_normal_functions": "標準正規分布のCDFとPDFの基準値を確かめる" },
  "処理": ["Φ(0)=0.5、Φ(1.96)≈0.975、φ(0)≈0.3989 を比べる"]
} */
void test_normal_functions() {
    expect(near(kadoka::information_gain::normal_cdf(0.0), 0.5, 1e-12), "Φ(0) は 0.5 であること");
    expect(near(kadoka::information_gain::normal_cdf(1.96), 0.975, 1e-3), "Φ(1.96) は約 0.975 であること");
    expect(near(kadoka::information_gain::normal_pdf(0.0), 0.39894228, 1e-7), "φ(0) は約 0.3989 であること");
}

/* {
  "責務": { "test_reversal_probability": "逆転確率が平均差と訪問数に従って下がり、同点で0.5になることを確かめる" },
  "処理": ["同点は0.5、大差は0に近い、同じ差なら訪問数が多いほど小さいことを比べる"]
} */
void test_reversal_probability() {
    const CandidateStats a = make_stats(0.3, 1.0, 4);
    expect(near(kadoka::information_gain::reversal_probability(a, a), 0.5, 1e-12), "同点の逆転確率は 0.5 であること");

    const CandidateStats far = make_stats(-20.0, 1.0, 4);
    expect(kadoka::information_gain::reversal_probability(a, far) < 1e-9, "大差の逆転確率はほぼ0であること");

    const CandidateStats few = make_stats(0.0, 1.0, 1);
    const CandidateStats many = make_stats(0.0, 1.0, 100);
    const CandidateStats leader_few = make_stats(0.5, 1.0, 1);
    const CandidateStats leader_many = make_stats(0.5, 1.0, 100);
    expect(kadoka::information_gain::reversal_probability(leader_few, few) >
               kadoka::information_gain::reversal_probability(leader_many, many),
           "訪問数が多いほど逆転確率は小さくなること");

    expect(near(kadoka::information_gain::reversal_probability(a, far),
                kadoka::information_gain::reversal_probability(far, a), 1e-15),
           "逆転確率は候補の順序に依らないこと");
}

/* {
  "責務": { "test_value_of_information": "情報獲得が非負で、訪問数の増加とともに小さくなり、分散が0なら0になることを確かめる" },
  "処理": ["同じ平均差で訪問数を増やすと VOI が単調に減ること、分散0で0になることを比べる"]
} */
void test_value_of_information() {
    const CandidateStats reference = make_stats(0.0, 1.0, 10);
    double previous = -1.0;
    for (std::size_t visits : {1, 2, 4, 16, 64}) {
        const double gain = kadoka::information_gain::value_of_information(make_stats(0.5, 1.0, visits), reference);
        expect(gain >= 0.0, "情報獲得は0以上であること");
        if (previous >= 0.0) {
            expect(gain < previous, "訪問数が増えると情報獲得は小さくなること");
        }
        previous = gain;
    }
    expect(near(kadoka::information_gain::value_of_information(make_stats(0.5, 0.0, 1), reference), 0.0, 1e-15),
           "分散が0なら情報獲得は0であること");
}

/* {
  "責務": { "test_priority_divides_by_cost": "優先度が計算費用に反比例することを確かめる" },
  "処理": ["費用を2倍にすると優先度が半分になることを比べる"]
} */
void test_priority_divides_by_cost() {
    const CandidateStats reference = make_stats(0.0, 1.0, 3);
    const double base = kadoka::information_gain::priority_index(make_stats(0.2, 1.0, 1, 1.0), reference);
    const double doubled = kadoka::information_gain::priority_index(make_stats(0.2, 1.0, 1, 2.0), reference);
    expect(base > 0.0, "優先度は正であること");
    expect(near(doubled * 2.0, base, 1e-12), "計算費用を2倍にすると優先度は半分になること");
}

/* {
  "責務": { "test_select_next_candidate": "候補の選択が空・単独・近接・同点・不正入力の各場合で決まった値を返すことを確かめる" },
  "処理": [
    "空は std::nullopt、1つなら 0 を返す",
    "首位が十分に確定し、首位に近い未確定の候補を、大差の候補より先に選ぶ",
    "同点なら番号の小さい候補を選ぶ",
    "費用が0以下の候補は std::invalid_argument で弾く"
  ]
} */
void test_select_next_candidate() {
    using kadoka::information_gain::select_next_candidate;
    expect(!select_next_candidate({}).has_value(), "候補が空なら選択しないこと");
    expect(select_next_candidate({make_stats(0.0, 1.0, 0)}) == std::optional<std::size_t>(0),
           "候補が1つなら 0 を選ぶこと");

    const std::vector<CandidateStats> near_and_far = {
        make_stats(1.0, 1.0, 1000),
        make_stats(0.99, 1.0, 1),
        make_stats(-5.0, 1.0, 1),
    };
    expect(select_next_candidate(near_and_far) == std::optional<std::size_t>(1),
           "首位に近い未確定の候補を大差の候補より先に選ぶこと");

    const std::vector<CandidateStats> ties = {make_stats(0.0, 1.0, 1), make_stats(0.0, 1.0, 1)};
    expect(select_next_candidate(ties) == std::optional<std::size_t>(0), "同点なら番号の小さい候補を選ぶこと");

    bool rejected = false;
    try {
        select_next_candidate({make_stats(0.0, 1.0, 1, 0.0)});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "計算費用が0の候補は例外で弾くこと");
}

/* {
  "責務": { "test_run_search_stop_reasons": "予算・評価回数・取消・候補無し・予算0の各停止理由と記録を確かめる" },
  "処理": [
    "予算3・費用1なら3回で BudgetExhausted になる",
    "評価回数上限2なら ExpansionLimit になる",
    "2回目の評価で nullopt を返すと Cancelled になり、評価は1回だけ数える",
    "候補が空なら NoCandidates になる",
    "予算0なら評価せず、事前の平均で最良を返す"
  ]
} */
void test_run_search_stop_reasons() {
    using kadoka::information_gain::run_search;
    const std::vector<CandidateStats> pair = {make_stats(0.0, 1.0, 0), make_stats(0.1, 1.0, 0)};
    const auto constant = [](std::size_t) -> std::optional<double> { return 0.0; };

    SearchConfig budget_config;
    budget_config.budget = 3.0;
    const auto by_budget = run_search(pair, budget_config, constant);
    expect(by_budget.stop == StopReason::BudgetExhausted && by_budget.expansions == 3, "予算3なら3回で止まること");
    expect(near(by_budget.spent_cost, 3.0, 1e-12), "使った費用は予算に一致すること");
    expect(by_budget.trace.size() == 3, "評価の記録は評価回数と一致すること");

    SearchConfig limit_config;
    limit_config.budget = 100.0;
    limit_config.max_expansions = 2;
    expect(run_search(pair, limit_config, constant).stop == StopReason::ExpansionLimit, "評価回数上限で止まること");

    int calls = 0;
    const auto cancel_on_second = [&calls](std::size_t) -> std::optional<double> {
        calls += 1;
        if (calls >= 2) {
            return std::nullopt;
        }
        return 0.0;
    };
    const auto cancelled = run_search(pair, budget_config, cancel_on_second);
    expect(cancelled.stop == StopReason::Cancelled && cancelled.expansions == 1, "取消された評価は数えないこと");

    expect(run_search({}, budget_config, constant).stop == StopReason::NoCandidates,
           "候補が空なら NoCandidates になること");

    SearchConfig zero_config;
    const auto zero = run_search(pair, zero_config, constant);
    expect(zero.stop == StopReason::BudgetExhausted && zero.expansions == 0, "予算0なら評価しないこと");
    expect(zero.best_index == std::optional<std::size_t>(1), "評価しない時は事前の平均で最良を返すこと");
}

/* {
  "責務": { "run_once_with_noise": "真の平均が最も高い候補を、決定的な雑音付きの評価で探索する" },
  "引数": { "budget": "探索に使う計算費用" },
  "戻り値": { "result": "探索の結果" },
  "処理": ["線形合同法の雑音を各評価に足す。雑音の seed は毎回同じにする"]
} */
kadoka::information_gain::SearchResult run_once_with_noise(double budget) {
    std::uint64_t state = 12345;
    const std::vector<double> true_means = {0.0, 1.0, 0.2};
    const auto sample = [&state, &true_means](std::size_t index) -> std::optional<double> {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const double unit = static_cast<double>(state >> 11) / static_cast<double>(1ULL << 53);
        return true_means[index] + (unit - 0.5);
    };
    SearchConfig config;
    config.budget = budget;
    const std::vector<CandidateStats> initial = {make_stats(0.0, 1.0, 0), make_stats(0.0, 1.0, 0),
                                                 make_stats(0.0, 1.0, 0)};
    return kadoka::information_gain::run_search(initial, config, sample);
}

/* {
  "責務": { "test_run_search_finds_best_and_is_deterministic": "雑音付きの探索が真の最良を選び、同じ入力で同じ記録になることを確かめる" },
  "処理": ["同じ設定で2回探索して trace が一致することと、最良が候補1になることを比べる"]
} */
void test_run_search_finds_best_and_is_deterministic() {
    const auto first = run_once_with_noise(60.0);
    const auto second = run_once_with_noise(60.0);
    expect(first.trace == second.trace, "同じ入力では評価の記録が一致すること");
    expect(first.best_index == std::optional<std::size_t>(1), "真の最良の候補を選ぶこと");
    expect(first.expansions == 60, "費用1の評価を予算の回数だけ行うこと");
}

} // namespace

/* {
  "責務": { "test_uniform_selection_spreads_visits": "除去 ablation の一様選択が訪問数を均等に配り、既定の選び方は従来どおり最良の候補に集中することを検証する（#555）" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "失敗時は std::runtime_error を送出する" }
} */
void test_uniform_selection_spreads_visits() {
    using kadoka::information_gain::run_search;
    using kadoka::information_gain::select_uniform_candidate;
    using kadoka::information_gain::SelectionRule;

    expect(!select_uniform_candidate({}).has_value(), "候補が空なら一様選択は nullopt を返すこと");
    std::vector<CandidateStats> probe(3);
    probe[0].visits = 2;
    probe[1].visits = 1;
    probe[2].visits = 1;
    expect(select_uniform_candidate(probe) == std::optional<std::size_t>(1),
           "訪問数が最少の候補を選び、同点は番号が小さい方とすること");

    const auto sample = [](std::size_t index) -> std::optional<double> { return index == 0 ? 100.0 : 0.0; };
    SearchConfig uniform;
    uniform.budget = 100.0;
    uniform.max_expansions = 9;
    uniform.selection = SelectionRule::Uniform;
    const auto spread = run_search(std::vector<CandidateStats>(3), uniform, sample);
    expect(spread.expansions == 9, "一様選択も評価回数の上限まで評価すること");
    std::vector<std::size_t> visits(3, 0);
    for (const std::size_t index : spread.trace) {
        visits[index] += 1;
    }
    expect(visits[0] == 3 && visits[1] == 3 && visits[2] == 3, "一様選択は各候補を同じ回数だけ評価すること");

    SearchConfig informed = uniform;
    informed.selection = SelectionRule::InformationGain;
    const auto focused = run_search(std::vector<CandidateStats>(3), informed, sample);
    expect(focused.best_index == std::optional<std::size_t>(0), "情報獲得の選び方は最良の候補を選ぶこと");
    expect(focused.trace != spread.trace, "既定の選び方と一様選択は評価の順序が異なること");
}

int main() {
    try {
        test_normal_functions();
        test_reversal_probability();
        test_value_of_information();
        test_priority_divides_by_cost();
        test_select_next_candidate();
        test_run_search_stop_reasons();
        test_run_search_finds_best_and_is_deterministic();
        test_uniform_selection_spreads_visits();
    } catch (const std::exception& error) {
        std::cerr << "pure_information_gain_search_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pure_information_gain_search_test passed\n";
    return 0;
}
