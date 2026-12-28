#include "kadoka/expert_connection/expert_connection.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::expert_connection::Bound;
using kadoka::expert_connection::BudgetInput;
using kadoka::expert_connection::BudgetPlan;
using kadoka::expert_connection::fuse_root_evidence;
using kadoka::expert_connection::FusionStatus;
using kadoka::expert_connection::plan_budget;
using kadoka::expert_connection::RootEvidence;
using kadoka::expert_connection::ScoreScale;
using kadoka::expert_connection::StopReason;

/* {
  "責務": "require: 条件が偽なら失敗理由を付けて例外を送出する",
  "処理": ["1: 条件が偽なら runtime_error を送出する"],
  "引数": { "condition": "期待する条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "make_evidence: テスト用の根の証拠を作る",
  "処理": ["1: 引数の値を RootEvidence に詰めて返す"],
  "引数": {
    "id": "expert_id",
    "move": "根手",
    "bound": "評価値の種別",
    "depth": "完了した深さ",
    "stop": "停止理由"
  },
  "戻り値": "根の証拠（尺度は Centipawn、ノード数は 1000、評価値は 10.0）",
  "副作用": "なし",
  "エラー": "なし"
} */
RootEvidence make_evidence(const std::string& id, const std::string& move, const Bound bound, const unsigned depth,
                           const StopReason stop) {
    RootEvidence evidence;
    evidence.expert_id = id;
    evidence.move = move;
    evidence.bound = bound;
    evidence.completed_depth = depth;
    evidence.stop = stop;
    evidence.nodes = 1000;
    evidence.score = 10.0;
    return evidence;
}

/* {
  "責務": "test_budget_split: 時間の割当と最終確定の予約が残量と一致することを検証する",
  "処理": [
    "1: 残量 10000 ms、expert 3 個では予約 1000 ms、各 3000 ms になることを確認する",
    "2: 残量 500 ms、expert 2 個では下限 300 ms が予約されることを確認する",
    "3: 残量 100 ms では全部を予約し、expert には 0 ms が割り当たることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_budget_split() {
    BudgetInput input;
    input.remaining = std::chrono::milliseconds(10000);
    input.expert_count = 3;
    const BudgetPlan plan = plan_budget(input);
    require(plan.experts.size() == 3, "expert 数の割当が一致しない");
    for (const auto& budget : plan.experts) {
        require(budget.time == std::chrono::milliseconds(3000), "時間の均等割当が一致しない");
        require(!budget.node_limit.has_value(), "ノード上限が無いのに割当がある");
    }
    require(plan.reserved_final == std::chrono::milliseconds(1000), "最終確定の予約が1割になっていない");

    input.remaining = std::chrono::milliseconds(500);
    input.expert_count = 2;
    const BudgetPlan small = plan_budget(input);
    require(small.reserved_final == std::chrono::milliseconds(300), "下限 300 ms の予約になっていない");
    require(small.experts[0].time == std::chrono::milliseconds(100), "残量の切り詰めが一致しない");

    input.remaining = std::chrono::milliseconds(100);
    const BudgetPlan tiny = plan_budget(input);
    require(tiny.reserved_final == std::chrono::milliseconds(100), "残量不足時に全部を予約していない");
    require(tiny.experts[0].time == std::chrono::milliseconds(0), "残量不足時の expert 時間が 0 でない");
}

/* {
  "責務": "test_budget_nodes: ノード上限の割当と予約の合計が上限と一致することを検証する",
  "処理": [
    "1: ノード上限 1000、expert 4 個では予約 100、各 225 になることを確認する",
    "2: 端数がある上限 1001、expert 3 個でも合計が上限と一致することを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_budget_nodes() {
    BudgetInput input;
    input.remaining = std::chrono::milliseconds(4000);
    input.node_limit = 1000;
    input.expert_count = 4;
    const BudgetPlan plan = plan_budget(input);
    require(plan.reserved_nodes == 100, "ノードの予約が1割になっていない");
    for (const auto& budget : plan.experts)
        require(budget.node_limit.value_or(0) == 225, "ノードの均等割当が一致しない");

    input.node_limit = 1001;
    input.expert_count = 3;
    const BudgetPlan odd = plan_budget(input);
    std::uint64_t total = odd.reserved_nodes;
    for (const auto& budget : odd.experts)
        total += budget.node_limit.value_or(0);
    require(total == 1001, "端数のあるノード上限で合計が一致しない");
}

/* {
  "責務": "test_budget_invalid: 不正な残量と expert 数を拒否することを検証する",
  "処理": [
    "1: 残量が負の時に invalid_argument が出ることを確認する",
    "2: expert 数が 0 の時に invalid_argument が出ることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければ runtime_error"
} */
void test_budget_invalid() {
    BudgetInput negative;
    negative.remaining = std::chrono::milliseconds(-1);
    bool rejected = false;
    try {
        plan_budget(negative);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "残量が負でも拒否されなかった");

    BudgetInput no_expert;
    no_expert.remaining = std::chrono::milliseconds(100);
    no_expert.expert_count = 0;
    rejected = false;
    try {
        plan_budget(no_expert);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "expert 数が 0 でも拒否されなかった");
}

/* {
  "責務": "test_fusion_empty_and_all_failed: 証拠が無い時と全 expert 失敗の時の結果を検証する",
  "処理": [
    "1: 空の入力は Empty になり、採用の値を持たないことを確認する",
    "2: 全件 Failed（根手が空）の入力は AllFailed になることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_fusion_empty_and_all_failed() {
    const std::vector<RootEvidence> none;
    const auto empty = fuse_root_evidence(none);
    require(empty.status == FusionStatus::Empty, "空の入力が Empty にならない");
    require(!empty.chosen.has_value(), "空の入力で採用が残っている");

    std::vector<RootEvidence> failed;
    failed.push_back(make_evidence("yuki", "", Bound::Estimate, 0, StopReason::Failed));
    failed.push_back(make_evidence("merry", "", Bound::Exact, 0, StopReason::Failed));
    const auto all_failed = fuse_root_evidence(failed);
    require(all_failed.status == FusionStatus::AllFailed, "全 expert 失敗が AllFailed にならない");
    require(!all_failed.chosen.has_value(), "全 expert 失敗で採用が残っている");
}

/* {
  "責務": "test_fusion_timeout_prefers_completed: 期限切れの途中結果より、完了した結果を選ぶことを検証する",
  "処理": [
    "1: 完了（深さ8）と期限切れ（深さ12）の両方の Estimate の証拠を統合する",
    "2: 完了した方の 7g7f が採用されることを確認する",
    "3: 完了が無く取消しだけの時は、取消しの結果が採用されることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_fusion_timeout_prefers_completed() {
    std::vector<RootEvidence> mixed;
    mixed.push_back(make_evidence("yuki", "2g2f", Bound::Estimate, 12, StopReason::Deadline));
    mixed.push_back(make_evidence("merry", "7g7f", Bound::Estimate, 8, StopReason::Completed));
    const auto result = fuse_root_evidence(mixed);
    require(result.status == FusionStatus::Adopted, "期限切れを含む統合が採用されない");
    require(result.chosen && result.chosen->move == "7g7f", "完了した結果が優先されない");

    std::vector<RootEvidence> cancelled;
    cancelled.push_back(make_evidence("yuki", "2g2f", Bound::Estimate, 5, StopReason::Cancelled));
    cancelled.push_back(make_evidence("merry", "3c3d", Bound::Estimate, 3, StopReason::Deadline));
    const auto only_partial = fuse_root_evidence(cancelled);
    require(only_partial.status == FusionStatus::Adopted, "途中結果だけの統合が採用されない");
    require(only_partial.chosen && only_partial.chosen->expert_id == "yuki",
            "途中結果の中で深さの大きい方が選ばれない");
}

/* {
  "責務": "test_fusion_exact_beats_estimate: 厳密な証拠が推定より優先され、深さの大小に依らないことを検証する",
  "処理": [
    "1: 深さ4の Exact が深さ20の Estimate より優先されることを確認する",
    "2: 境界（Lower）は点の推定より後に置かれることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_fusion_exact_beats_estimate() {
    std::vector<RootEvidence> items;
    items.push_back(make_evidence("merry", "3c3d", Bound::Estimate, 20, StopReason::Completed));
    items.push_back(make_evidence("yuki", "3c3d", Bound::Exact, 4, StopReason::Completed));
    const auto result = fuse_root_evidence(items);
    require(result.status == FusionStatus::Adopted, "Exact を含む統合が採用されない");
    require(result.chosen && result.chosen->bound == Bound::Exact, "Exact が優先されない");

    std::vector<RootEvidence> bounds;
    bounds.push_back(make_evidence("merry", "3c3d", Bound::Lower, 30, StopReason::Completed));
    bounds.push_back(make_evidence("yuki", "2g2f", Bound::Estimate, 2, StopReason::Completed));
    const auto with_bound = fuse_root_evidence(bounds);
    require(with_bound.chosen && with_bound.chosen->expert_id == "yuki", "境界が点の推定より優先されている");
}

/* {
  "責務": "test_fusion_mixed_scale: 尺度が混在する統合を拒否し、失敗した証拠は尺度の判定から外すことを検証する",
  "処理": [
    "1: Centipawn と WinRate が使える証拠に混在すると MixedScale になることを確認する",
    "2: 混在していても WinRate が Failed なら、残りの Centipawn だけで採用されることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_fusion_mixed_scale() {
    RootEvidence cp = make_evidence("yuki", "2g2f", Bound::Estimate, 10, StopReason::Completed);
    RootEvidence win = make_evidence("merry", "7g7f", Bound::Estimate, 10, StopReason::Completed);
    win.scale = ScoreScale::WinRate;
    win.score = 0.55;

    std::vector<RootEvidence> mixed{cp, win};
    require(fuse_root_evidence(mixed).status == FusionStatus::MixedScale, "異尺度が MixedScale にならない");

    win.stop = StopReason::Failed;
    win.move.clear();
    std::vector<RootEvidence> with_failed{cp, win};
    const auto result = fuse_root_evidence(with_failed);
    require(result.status == FusionStatus::Adopted, "失敗した異尺度の証拠で統合が止まっている");
    require(result.chosen && result.chosen->expert_id == "yuki", "残りの証拠が採用されない");
}

/* {
  "責務": "test_fusion_contradiction: 厳密な証拠どうしの矛盾を拒否し、同じ根手は矛盾としないことを検証する",
  "処理": [
    "1: 2つの Exact が異なる根手を指すと ContradictoryExact になることを確認する",
    "2: 同じ根手の Exact どうしは Adopted になることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_fusion_contradiction() {
    std::vector<RootEvidence> conflict;
    conflict.push_back(make_evidence("yuki", "2g2f", Bound::Exact, 9, StopReason::Completed));
    conflict.push_back(make_evidence("merry", "7g7f", Bound::Exact, 9, StopReason::Completed));
    require(fuse_root_evidence(conflict).status == FusionStatus::ContradictoryExact, "矛盾する Exact が拒否されない");

    std::vector<RootEvidence> agree;
    agree.push_back(make_evidence("yuki", "2g2f", Bound::Exact, 9, StopReason::Completed));
    agree.push_back(make_evidence("merry", "2g2f", Bound::Exact, 6, StopReason::Completed));
    require(fuse_root_evidence(agree).status == FusionStatus::Adopted, "一致する Exact が採用されない");
}

/* {
  "責務": "test_fusion_order_independent: 入力の順序を変えても同じ証拠が採用されることを検証する",
  "処理": [
    "1: 同じ種別・深さ・ノード数の2件を、順序を入れ替えて統合する",
    "2: どちらの順でも expert_id の辞書順で小さい方が採用されることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_fusion_order_independent() {
    const RootEvidence a = make_evidence("alpha", "2g2f", Bound::Estimate, 7, StopReason::Completed);
    const RootEvidence b = make_evidence("beta", "7g7f", Bound::Estimate, 7, StopReason::Completed);
    std::vector<RootEvidence> ab{a, b};
    std::vector<RootEvidence> ba{b, a};
    const auto first = fuse_root_evidence(ab);
    const auto second = fuse_root_evidence(ba);
    require(first.chosen && second.chosen, "順序を変えると採用が変わる");
    require(first.chosen->expert_id == "alpha" && second.chosen->expert_id == "alpha",
            "同点時の決め方が expert_id の辞書順でない");
}

/* {
  "責務": "test_fusion_fallback_last: fallback の結果が、同じ条件の主探索の結果より後に置かれることを検証する",
  "処理": [
    "1: 深さ10の fallback と深さ3の主探索（Estimate）を統合すると、主探索が採用されることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_fusion_fallback_last() {
    RootEvidence fallback = make_evidence("cheap", "2g2f", Bound::Estimate, 10, StopReason::Completed);
    fallback.fallback = true;
    std::vector<RootEvidence> items{fallback, make_evidence("yuki", "7g7f", Bound::Estimate, 3, StopReason::Completed)};
    const auto result = fuse_root_evidence(items);
    require(result.chosen && result.chosen->expert_id == "yuki", "fallback が主探索より優先された");
}

/* {
  "責務": "test_fusion_invalid: 不正な証拠を拒否することを検証する",
  "処理": [
    "1: expert_id が空の証拠を拒否する",
    "2: 評価値が NaN の証拠を拒否する",
    "3: 完了した証拠で根手が空のものを拒否する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければ runtime_error"
} */
void test_fusion_invalid() {
    auto expect_rejected = [](const RootEvidence& item, const std::string& message) {
        std::vector<RootEvidence> items{item};
        bool rejected = false;
        try {
            fuse_root_evidence(items);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, message);
    };

    expect_rejected(make_evidence("", "2g2f", Bound::Exact, 1, StopReason::Completed),
                    "expert_id が空でも拒否されなかった");

    RootEvidence nan_score = make_evidence("yuki", "2g2f", Bound::Exact, 1, StopReason::Completed);
    nan_score.score = std::numeric_limits<double>::quiet_NaN();
    expect_rejected(nan_score, "評価値が NaN でも拒否されなかった");

    expect_rejected(make_evidence("yuki", "", Bound::Exact, 1, StopReason::Completed),
                    "完了した証拠で根手が空でも拒否されなかった");
}

/* {
  "責務": "test_to_search_limits: 割当を SearchLimits へ変換する時間・ノード上限と、負の時間の拒否を検証する",
  "処理": ["1: 時間とノード上限が入ることを確かめる", "2: ノード上限が無い時は空のままであることを確かめる", "3: 負の時間が拒否されることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗すると runtime_error"
} */
void test_to_search_limits() {
    using kadoka::expert_connection::ExpertBudget;
    using kadoka::expert_connection::to_search_limits;

    const auto limits = to_search_limits(ExpertBudget{std::chrono::milliseconds(1000), 5000});
    require(limits.time_limit.has_value() && limits.time_limit->count() == 1000, "時間が SearchLimits へ入らなかった");
    require(limits.node_limit.has_value() && *limits.node_limit == 5000, "ノード上限が SearchLimits へ入らなかった");
    require(!limits.depth_limit.has_value(), "depth_limit は空のままであるべき");

    const auto unlimited = to_search_limits(ExpertBudget{std::chrono::milliseconds(200), std::nullopt});
    require(!unlimited.node_limit.has_value(), "ノード無制限が空のまま変換されなかった");

    bool rejected = false;
    try {
        (void)to_search_limits(ExpertBudget{std::chrono::milliseconds(-1), std::nullopt});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "負の時間が拒否されなかった");
}

/* {
  "責務": "test_run_experts: 呼び出し口の受け口が、予算の割当・例外の失敗化・記録・統合を行うことを検証する（#518。YukiExpert の実体は使わない）",
  "処理": [
    "1: 予算 3000 ms、expert 3 個で各 expert に 1000 ms が渡ることを確認する",
    "2: 1 個目が例外、2 個目が完了した厳密な証拠、3 個目が途中停止なら、2 個目が採用され records が 3 件で 1 個目は Failed になることを確認する",
    "3: 全 expert が例外なら AllFailed になることを確認する",
    "4: 尺度の違う完了結果が混在すれば MixedScale になることを確認する",
    "5: expert が空、expert_id が空、呼び出し口が空なら invalid_argument になることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_run_experts() {
    using kadoka::expert_connection::ExpertEntry;
    using kadoka::expert_connection::run_experts;
    using kadoka::shogi::SearchLimits;

    /* 1: 予算の受け渡し。 */
    std::vector<std::int64_t> seen_ms;
    auto recorder = [&seen_ms](const SearchLimits& limits, std::stop_token) {
        seen_ms.push_back(limits.time_limit ? limits.time_limit->count() : -1);
        return make_evidence("rec", "7g7f", Bound::Exact, 10, StopReason::Completed);
    };
    const std::vector<ExpertEntry> budget_experts{ExpertEntry{"a", recorder}, ExpertEntry{"b", recorder},
                                                  ExpertEntry{"c", recorder}};
    (void)run_experts(BudgetInput{std::chrono::milliseconds(3000), std::nullopt, 1}, budget_experts);
    require(seen_ms.size() == 3, "呼び出し口が expert の数だけ呼ばれなかった");
    for (const auto ms : seen_ms)
        require(ms == 900 || ms == 1000, "割当時間が SearchLimits へ渡らなかった");

    /* 2: 例外の失敗化と採用。 */
    const std::vector<ExpertEntry> mixed{
        ExpertEntry{"thrower",
                    [](const SearchLimits&, std::stop_token) -> RootEvidence { throw std::runtime_error("boom"); }},
        ExpertEntry{"good",
                    [](const SearchLimits&, std::stop_token) {
                        return make_evidence("good", "2g2f", Bound::Exact, 12, StopReason::Completed);
                    }},
        ExpertEntry{"late",
                    [](const SearchLimits&, std::stop_token) {
                        return make_evidence("late", "7g7f", Bound::Estimate, 5, StopReason::Deadline);
                    }},
    };
    const auto result = run_experts(BudgetInput{std::chrono::milliseconds(3000), std::nullopt, 1}, mixed);
    require(result.records.size() == 3, "記録が expert の数と一致しない");
    require(result.records[0].stop == StopReason::Failed && result.records[0].expert_id == "thrower",
            "例外の expert が Failed として記録されなかった");
    require(result.fusion.status == FusionStatus::Adopted, "統合が採用にならなかった");
    require(result.fusion.chosen.has_value() && result.fusion.chosen->expert_id == "good",
            "完了した厳密な証拠が採用されなかった");

    /* 3: 全 expert 失敗。 */
    const std::vector<ExpertEntry> all_failed{
        ExpertEntry{"x", [](const SearchLimits&, std::stop_token) -> RootEvidence { throw std::runtime_error("x"); }},
        ExpertEntry{"y", [](const SearchLimits&, std::stop_token) -> RootEvidence { throw std::runtime_error("y"); }},
    };
    const auto failed = run_experts(BudgetInput{std::chrono::milliseconds(2000), std::nullopt, 1}, all_failed);
    require(failed.fusion.status == FusionStatus::AllFailed, "全 expert 失敗が AllFailed にならなかった");

    /* 4: 異尺度の混在。 */
    const std::vector<ExpertEntry> scales{
        ExpertEntry{"cp",
                    [](const SearchLimits&, std::stop_token) {
                        return make_evidence("cp", "7g7f", Bound::Exact, 8, StopReason::Completed);
                    }},
        ExpertEntry{"wr",
                    [](const SearchLimits&, std::stop_token) {
                        auto evidence = make_evidence("wr", "7g7f", Bound::Exact, 8, StopReason::Completed);
                        evidence.scale = ScoreScale::WinRate;
                        evidence.score = 0.5;
                        return evidence;
                    }},
    };
    const auto mixed_scale = run_experts(BudgetInput{std::chrono::milliseconds(2000), std::nullopt, 1}, scales);
    require(mixed_scale.fusion.status == FusionStatus::MixedScale, "異尺度が統合されてしまった");

    /* 5: 不正な入力。 */
    bool rejected_empty = false;
    try {
        (void)run_experts(BudgetInput{std::chrono::milliseconds(1000), std::nullopt, 1}, std::vector<ExpertEntry>{});
    } catch (const std::invalid_argument&) {
        rejected_empty = true;
    }
    require(rejected_empty, "expert が空の入力が拒否されなかった");

    bool rejected_id = false;
    try {
        (void)run_experts(BudgetInput{std::chrono::milliseconds(1000), std::nullopt, 1},
                          std::vector<ExpertEntry>{ExpertEntry{"", recorder}});
    } catch (const std::invalid_argument&) {
        rejected_id = true;
    }
    require(rejected_id, "expert_id が空の入力が拒否されなかった");

    bool rejected_null = false;
    try {
        (void)run_experts(BudgetInput{std::chrono::milliseconds(1000), std::nullopt, 1},
                          std::vector<ExpertEntry>{ExpertEntry{"n", nullptr}});
    } catch (const std::invalid_argument&) {
        rejected_null = true;
    }
    require(rejected_null, "呼び出し口が空の入力が拒否されなかった");
}

} /* namespace */

int main() {
    try {
        test_budget_split();
        test_budget_nodes();
        test_budget_invalid();
        test_fusion_empty_and_all_failed();
        test_fusion_timeout_prefers_completed();
        test_fusion_exact_beats_estimate();
        test_fusion_mixed_scale();
        test_fusion_contradiction();
        test_fusion_order_independent();
        test_fusion_fallback_last();
        test_fusion_invalid();
        test_to_search_limits();
        test_run_experts();
    } catch (const std::exception& error) {
        std::cerr << "expert_connection_test: " << error.what() << '\n';
        return 1;
    }
    std::cout << "expert_connection_test: ok\n";
    return 0;
}
