#include "kadoka/alpha_beta/evaluator_comparison.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::alpha_beta;

/* {
  "責務": "[require: 条件が偽なら失敗理由つきで例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[期待条件が偽なら runtime_error]"
} */
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[expect_invalid: 処理が invalid_argument を投げることを確かめる]",
  "引数": "[fn: 試す処理] [what: 試す内容の説明]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[投げなければ runtime_error]"
} */
template <typename Fn> void expect_invalid(Fn fn, const std::string& what) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("expected invalid_argument: " + what);
}

/* {
  "責務": "[test_budget_rejects_bad_limits: 上限が 0 以下・負・有限でない場合を拒否することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[拒否されなければ runtime_error]"
} */
void test_budget_rejects_bad_limits() {
    expect_invalid([] { (void)ComparisonBudget(BudgetMetric::Nodes, 0.0); }, "zero limit");
    expect_invalid([] { (void)ComparisonBudget(BudgetMetric::CpuTime, -1.0); }, "negative limit");
    expect_invalid([] { (void)ComparisonBudget(BudgetMetric::Nodes, std::numeric_limits<double>::quiet_NaN()); },
                   "NaN limit");
    expect_invalid([] { (void)ComparisonBudget(BudgetMetric::CpuTime, std::numeric_limits<double>::infinity()); },
                   "infinite limit");
    const ComparisonBudget ok(BudgetMetric::Nodes, 1000.0);
    require(ok.metric() == BudgetMetric::Nodes, "metric must be kept as given");
    require(ok.limit() == 1000.0, "limit must be kept as given");
}

/* {
  "責務": "[test_metric_selects_field: 指標の選択で、ノード数と CPU 時間のどちらを上限に使うかが変わることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[判定が指標と合わなければ runtime_error]"
} */
void test_metric_selects_field() {
    const ComparisonRecord record{"nnue", 100, 0.5, ComparisonOutcome::Win};
    require(ComparisonBudget(BudgetMetric::Nodes, 100.0).within(record), "100 nodes fits a 100 node budget");
    require(!ComparisonBudget(BudgetMetric::Nodes, 99.0).within(record), "100 nodes exceeds a 99 node budget");
    require(ComparisonBudget(BudgetMetric::CpuTime, 0.5).within(record), "0.5 s fits a 0.5 s budget");
    require(!ComparisonBudget(BudgetMetric::CpuTime, 0.4).within(record), "0.5 s exceeds a 0.4 s budget");
    require(!ComparisonBudget(BudgetMetric::Nodes, 50.0).within(record) &&
                ComparisonBudget(BudgetMetric::CpuTime, 1.0).within(record),
            "the two metrics must be judged independently");
}

/* {
  "責務": "[test_summarize_counts_inside_budget: 予算内の局だけを評価器ごとに数え、予算超えを別に数えることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[集計が期待と違えば runtime_error]"
} */
void test_summarize_counts_inside_budget() {
    const std::vector<ComparisonRecord> records = {
        {"nnue", 100, 0.2, ComparisonOutcome::Win},         {"nnue", 100, 0.2, ComparisonOutcome::Draw},
        {"nnue", 300, 0.9, ComparisonOutcome::Loss},        {"handcrafted", 90, 0.1, ComparisonOutcome::Loss},
        {"handcrafted", 100, 0.3, ComparisonOutcome::Loss}, {"mlp", 500, 0.5, ComparisonOutcome::Win},
    };
    const auto by_nodes = summarize_by_budget(records, ComparisonBudget(BudgetMetric::Nodes, 200.0));
    require(by_nodes.size() == 3, "three evaluators must be summarized");
    require(by_nodes[0].evaluator == "handcrafted" && by_nodes[1].evaluator == "mlp" && by_nodes[2].evaluator == "nnue",
            "summaries must be sorted by evaluator name");
    const EvaluatorSummary& nnue = by_nodes[2];
    require(nnue.games == 2 && nnue.wins == 1 && nnue.draws == 1 && nnue.losses == 0 && nnue.over_budget == 1,
            "nnue counts inside and over the node budget are wrong");
    require(nnue.score_rate.has_value() && *nnue.score_rate == 0.75, "nnue score rate must be (1 + 0.5) / 2");
    const EvaluatorSummary& mlp = by_nodes[1];
    require(mlp.games == 0 && mlp.over_budget == 1 && !mlp.score_rate.has_value(),
            "an evaluator with no game inside the budget has no score rate");

    const auto by_cpu = summarize_by_budget(records, ComparisonBudget(BudgetMetric::CpuTime, 0.25));
    const EvaluatorSummary& hc = by_cpu[0];
    require(hc.evaluator == "handcrafted" && hc.games == 1 && hc.losses == 1 && hc.over_budget == 1,
            "handcrafted counts under the CPU budget are wrong");
    require(by_cpu[2].evaluator == "nnue" && by_cpu[2].games == 2 && by_cpu[2].wins == 1 && by_cpu[2].draws == 1 &&
                by_cpu[2].over_budget == 1,
            "the CPU budget must judge CPU seconds, not nodes");
}

/* {
  "責務": "[test_summarize_rejects_bad_records: 評価器の名前が空、または CPU 時間が負の記録を拒否することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[拒否されなければ runtime_error]"
} */
void test_summarize_rejects_bad_records() {
    const ComparisonBudget budget(BudgetMetric::CpuTime, 1.0);
    expect_invalid([&budget] { (void)summarize_by_budget({{"", 1, 0.1, ComparisonOutcome::Win}}, budget); },
                   "empty evaluator name");
    expect_invalid([&budget] { (void)summarize_by_budget({{"x", 1, -0.1, ComparisonOutcome::Win}}, budget); },
                   "negative cpu seconds");
}

} /* namespace */

int main() {
    try {
        test_budget_rejects_bad_limits();
        test_metric_selects_field();
        test_summarize_counts_inside_budget();
        test_summarize_rejects_bad_records();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "evaluator_comparison_test failed: %s\n", error.what());
        return 1;
    }
    std::puts("evaluator_comparison_test: all checks passed");
    return 0;
}
