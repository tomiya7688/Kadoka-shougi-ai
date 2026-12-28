#include "kadoka/merry_slime/budget_plan.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::merry_slime::BudgetPlan;
using kadoka::merry_slime::BudgetRequest;
using kadoka::merry_slime::consume_budget;
using kadoka::merry_slime::ExpertSpec;
using kadoka::merry_slime::plan_expert_budget;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_expert: 検証用の取消可能な専門AIの宣言を作る],
//   処理: [1: 識別子と系統を設定する] [2: 取消可能として返す],
//   引数: [id: 識別子],
//   戻り値: [spec: 専門AIの宣言],
//   副作用: [なし],
//   エラー: [なし]
// }
ExpertSpec make_expert(const std::string& id) {
    ExpertSpec spec;
    spec.id = id;
    spec.family = "family-" + id;
    spec.version = "v1";
    spec.provenance = "test";
    spec.cancellable = true;
    return spec;
}

// {
//   責務: [test_proportional_split: 残り時間とノードが予約を除いて重みの比で割り当てられ、ノードの合計が残りを超えないことを検証する],
//   処理: [1: 重み1と3で割り当てる] [2: 時間が比例することを確かめる] [3: ノードが切り捨てで残りを超えないことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_proportional_split() {
    const std::vector<ExpertSpec> experts{make_expert("a"), make_expert("b")};
    const std::vector<double> weights{1.0, 3.0};
    BudgetRequest request;
    request.remaining_ms = 1000.0;
    request.remaining_nodes = 1001;
    request.reserve_ms = 200.0;
    request.reserve_nodes = 1;

    const BudgetPlan plan = plan_expert_budget(request, experts, weights);
    require(plan.shares.size() == 2, "share count must match experts");
    require(plan.shares[0].expert_id == "a" && plan.shares[1].expert_id == "b", "shares keep declaration order");
    require(std::abs(plan.shares[0].time_ms - 200.0) < 1e-9, "weight 1 gets a quarter of 800 ms");
    require(std::abs(plan.shares[1].time_ms - 600.0) < 1e-9, "weight 3 gets three quarters of 800 ms");
    require(plan.shares[0].nodes == 250, "1000 nodes split 1:3 floors to 250");
    require(plan.shares[1].nodes == 750, "1000 nodes split 1:3 floors to 750");
    require(plan.reserve_ms == 200.0 && plan.reserve_nodes == 1, "reserve is kept as requested");
    const std::uint64_t total_nodes = plan.shares[0].nodes + plan.shares[1].nodes;
    require(total_nodes <= request.remaining_nodes - request.reserve_nodes, "node shares must not exceed the budget");
}

// {
//   責務: [test_reserve_all_leaves_nothing: 予約が残り全体に等しいとき、専門AIへは何も割り当てないことを検証する],
//   処理: [1: 予約と残りを同じ値にする] [2: 割り当てが0であることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_reserve_all_leaves_nothing() {
    const std::vector<ExpertSpec> experts{make_expert("a")};
    const std::vector<double> weights{2.0};
    BudgetRequest request;
    request.remaining_ms = 50.0;
    request.remaining_nodes = 10;
    request.reserve_ms = 50.0;
    request.reserve_nodes = 10;

    const BudgetPlan plan = plan_expert_budget(request, experts, weights);
    require(plan.shares[0].time_ms == 0.0, "no time is left for experts");
    require(plan.shares[0].nodes == 0, "no nodes are left for experts");
}

// {
//   責務: [test_invalid_inputs: 不正な予算・宣言・重みを invalid_argument で拒否することを検証する],
//   処理: [1: 負の時間・NaN・予約超過・重みの個数不一致・重みの0と非有限を拒否する] [2: 識別子の空・重複と取消不可を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければ runtime_error]
// }
void test_invalid_inputs() {
    const std::vector<ExpertSpec> experts{make_expert("a")};
    const std::vector<double> weights{1.0};
    BudgetRequest ok;
    ok.remaining_ms = 10.0;
    ok.remaining_nodes = 10;

    auto expect_throw = [&](const BudgetRequest& request, const std::vector<ExpertSpec>& specs,
                            const std::vector<double>& w, const std::string& message) {
        bool thrown = false;
        try {
            (void)plan_expert_budget(request, specs, w);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, message);
    };

    BudgetRequest negative = ok;
    negative.remaining_ms = -1.0;
    expect_throw(negative, experts, weights, "negative remaining_ms must throw");

    BudgetRequest nan_time = ok;
    nan_time.remaining_ms = std::numeric_limits<double>::quiet_NaN();
    expect_throw(nan_time, experts, weights, "NaN remaining_ms must throw");

    BudgetRequest over_reserve = ok;
    over_reserve.reserve_ms = 11.0;
    expect_throw(over_reserve, experts, weights, "reserve_ms above remaining_ms must throw");

    BudgetRequest over_nodes = ok;
    over_nodes.reserve_nodes = 11;
    expect_throw(over_nodes, experts, weights, "reserve_nodes above remaining_nodes must throw");

    expect_throw(ok, experts, std::vector<double>{}, "weight count mismatch must throw");
    expect_throw(ok, experts, std::vector<double>{0.0}, "zero weight must throw");
    expect_throw(ok, experts, std::vector<double>{std::numeric_limits<double>::infinity()},
                 "infinite weight must throw");

    ExpertSpec empty_id = make_expert("");
    expect_throw(ok, std::vector<ExpertSpec>{empty_id}, weights, "empty expert id must throw");

    expect_throw(ok, std::vector<ExpertSpec>{make_expert("a"), make_expert("a")}, std::vector<double>{1.0, 1.0},
                 "duplicate expert id must throw");

    ExpertSpec fixed = make_expert("fixed");
    fixed.cancellable = false;
    expect_throw(ok, std::vector<ExpertSpec>{fixed}, weights, "non-cancellable expert must throw");
}

// {
//   責務: [test_consume_budget: 使用量が残りから差し引かれ、予約が保たれ、予約を侵す使用量が拒否されることを検証する],
//   処理: [1: 使用後の残りと予約を確かめる] [2: 予約を侵す時間・ノード数が拒否されることを確かめる] [3: 不正な使用量が拒否されることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_consume_budget() {
    BudgetRequest before;
    before.remaining_ms = 1000.0;
    before.remaining_nodes = 500;
    before.reserve_ms = 100.0;
    before.reserve_nodes = 50;

    const BudgetRequest after = consume_budget(before, 300.0, 200);
    require(std::abs(after.remaining_ms - 700.0) < 1e-9, "spent time is subtracted from remaining time");
    require(after.remaining_nodes == 300, "spent nodes are subtracted from remaining nodes");
    require(after.reserve_ms == 100.0 && after.reserve_nodes == 50, "reserve is kept after consumption");

    const BudgetRequest exact = consume_budget(before, 900.0, 450);
    require(std::abs(exact.remaining_ms - 100.0) < 1e-9 && exact.remaining_nodes == 50,
            "using up everything except the reserve is allowed");

    bool time_rejected = false;
    try {
        (void)consume_budget(before, 900.5, 0);
    } catch (const std::invalid_argument&) {
        time_rejected = true;
    }
    require(time_rejected, "spending into the time reserve must throw");

    bool node_rejected = false;
    try {
        (void)consume_budget(before, 0.0, 451);
    } catch (const std::invalid_argument&) {
        node_rejected = true;
    }
    require(node_rejected, "spending into the node reserve must throw");

    bool negative_rejected = false;
    try {
        (void)consume_budget(before, -1.0, 0);
    } catch (const std::invalid_argument&) {
        negative_rejected = true;
    }
    require(negative_rejected, "negative spent time must throw");
}

} // namespace

int main() {
    try {
        test_proportional_split();
        test_reserve_all_leaves_nothing();
        test_invalid_inputs();
        test_consume_budget();
    } catch (const std::exception& error) {
        std::cerr << "merry_slime_budget_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_budget_test passed\n";
    return 0;
}
