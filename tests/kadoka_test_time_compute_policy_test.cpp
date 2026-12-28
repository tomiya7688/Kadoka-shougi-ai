#include "kadoka/test_time/compute_policy.hpp"
#include "kadoka/test_time/search_limits.hpp"

#include <iostream>
#include <stdexcept>

using namespace kadoka::test_time;

// { "責務": "条件が偽なら失敗させる", "引数": { "condition": "条件", "message": "理由" } }
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// { "責務": "invalid_argument が出ることを確かめる", "引数": { "action": "処理" } }
template <typename Action> void expect_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("expected invalid_argument");
}

/*
{
  "責務": "難しい局面だけ計算で損失が減る合成環境",
  "フィールド": { "hard_": "難しい局面か", "left_": "残りの改善回数" }
}
*/
class Synthetic final : public ComputeEnvironment {
  public:
    // { "責務": "局面の種類を指定して作る", "引数": { "hard": "難しい局面か" } }
    explicit Synthetic(const bool hard) : hard_(hard), left_(hard ? 6 : 0) {}
    // { "責務": "複製する", "戻り値": "複製" }
    std::unique_ptr<ComputeEnvironment> clone() const override {
        return std::make_unique<Synthetic>(*this);
    }
    // { "責務": "難しさと候補差を観測する", "戻り値": "観測値" }
    ComputeState observe() const override {
        return {
            .candidate_gap_cp = hard_ ? 0.0 : 900.0, .confidence = hard_ ? 0.2 : 0.9, .difficulty = hard_ ? 0.9 : 0.1};
    }
    // { "責務": "使用量を返す", "戻り値": "常に 10" }
    std::optional<std::uint64_t> cost(ComputeAction) const override {
        return 10;
    }
    // { "責務": "deepen は改善し、branch_expand は改善しない", "引数": { "action": "行動" } }
    void apply(const ComputeAction action) override {
        if (action == ComputeAction::deepen && left_ > 0)
            --left_;
    }
    // { "責務": "損失を返す", "戻り値": "残り改善回数" }
    double regret() const override {
        return left_;
    }

  private:
    bool hard_;
    int left_;
};

// { "責務": "学習、判断、保存、同一予算比較、対局判定、変換を検査する", "戻り値": "成功時 0" }
int main() {
    EnvironmentSet set;
    for (const bool hard : {false, true, false, true})
        set.push_back(std::make_unique<Synthetic>(hard));
    const auto samples = collect_samples(set, 80);
    const auto policy = LearnedComputePolicy::fit(samples);
    const BudgetPolicy limits{.min_units = 0, .max_units = 80};
    const double price = select_unit_price({0.0, 0.05, 1.0}, set, 30, policy, limits);
    check(price == 0.05, "the price with the lowest regret should be selected");

    const RunSummary fixed = run_fixed(set, 30);
    const RunSummary learned = run_learned(set, 30, policy, price, limits);
    check(learned.total_units <= 120 && fixed.total_units == 120, "same total budget");
    check(learned.mean_regret < fixed.mean_regret, "learned allocation should reduce regret");
    check(learned.easy_units < fixed.easy_units && learned.easy_positions == 2, "easy positions should save");

    const ComputeState hard{.confidence = 0.2, .difficulty = 0.9, .remaining_units = 80};
    check(policy.decide(hard, 10, 10, price) == ComputeAction::deepen, "hard position should deepen");
    check(policy.decide(hard, 100, 100, price) == ComputeAction::stop, "no remaining budget should stop");
    check(LearnedComputePolicy::fit({{hard, ComputeAction::branch_expand, 1.0}}).decide(hard, 10, 10, 0.0) ==
              ComputeAction::branch_expand,
          "only trained branch expand should be chosen");

    const auto restored = LearnedComputePolicy::parse(policy.serialize());
    check(restored.serialize() == policy.serialize(), "round trip");
    expect_invalid([] { (void)LearnedComputePolicy::parse("other"); });
    expect_invalid([] { (void)LearnedComputePolicy::fit({}); });
    expect_invalid([&] { (void)run_learned(set, 30, policy, -1.0, limits); });
    expect_invalid([&] { (void)run_fixed({}, 30); });

    check(judge_matches(70, 0, 30).improved, "70 of 100 should be an improvement");
    check(!judge_matches(52, 0, 48).improved, "52 of 100 is inconclusive");
    expect_invalid([] { (void)judge_matches(0, 0, 0); });

    check(to_search_limits(5, BudgetUnit::nodes).node_limit == 5U, "nodes");
    check(to_search_limits(5, BudgetUnit::milliseconds).time_limit->count() == 5, "time");
    expect_invalid([] { (void)to_search_limits(0, BudgetUnit::nodes); });

    std::cout << "kadoka_test_time_compute_policy_test: ok\n";
    return 0;
}
