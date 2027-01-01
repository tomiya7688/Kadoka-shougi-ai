#include "kadoka/tuning/population_training.hpp"

#include <cstddef>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::tuning::ParameterSpace;
using kadoka::tuning::ParameterSpec;
using kadoka::tuning::PopulationAction;
using kadoka::tuning::PopulationDecision;
using kadoka::tuning::PopulationOptions;
using kadoka::tuning::PopulationScheduler;

/* {"責務": "require: 条件が偽なら失敗理由を付けて例外を送出する", "引数": {"condition": "期待する条件", "message": "失敗理由"}, "エラー": "条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "expect_throw: 処理が指定の例外を送出することを確認する", "引数": {"action": "検査する処理", "message": "失敗理由"}, "エラー": "例外が送出されなければruntime_error"} */
template <typename Error, typename Action> void expect_throw(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const Error&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {"責務": "make_space: 2つのパラメータを持つ探索空間を作る", "戻り値": "x in [0,1] と y in [10,20] の探索空間"} */
ParameterSpace make_space() {
    ParameterSpace space;
    space.parameters.push_back(ParameterSpec{"x", 0.0, 1.0, 3});
    space.parameters.push_back(ParameterSpec{"y", 10.0, 20.0, 3});
    return space;
}

/* {"責務": "in_range: 個体の設定が探索空間の範囲内か確認する", "引数": {"values": "設定", "space": "探索空間"}, "戻り値": "全パラメータが範囲内ならtrue"} */
bool in_range(const std::vector<kadoka::tuning::ParameterValue>& values, const ParameterSpace& space) {
    if (values.size() != space.parameters.size())
        return false;
    for (std::size_t i = 0; i < values.size(); ++i) {
        const ParameterSpec& spec = space.parameters[i];
        if (values[i].name != spec.name || !(values[i].value >= spec.min && values[i].value <= spec.max))
            return false;
    }
    return true;
}

/* {"責務": "same_values: 2つの設定の名前と値が一致するか確認する", "引数": {"a": "設定1", "b": "設定2"}, "戻り値": "件数・名前・値がすべて一致すればtrue"} */
bool same_values(const std::vector<kadoka::tuning::ParameterValue>& a,
                 const std::vector<kadoka::tuning::ParameterValue>& b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].name != b[i].name || a[i].value != b[i].value)
            return false;
    }
    return true;
}

/* {"責務": "test_sequential_selection_is_round_robin: 逐次実行では累計stepが少ない個体から順に選ばれる", "処理": ["1: 4個体を1 stepずつ報告する", "2: 選ばれる順が0,1,2,3,0になることを確認する"]} */
void test_sequential_selection_is_round_robin() {
    PopulationOptions options;
    options.population_size = 4;
    PopulationScheduler scheduler(make_space(), options, "init");

    const std::vector<std::size_t> expected{0, 1, 2, 3, 0};
    for (const std::size_t want : expected) {
        const std::size_t picked = scheduler.next_member();
        require(picked == want, "sequential selection must follow the least-trained member");
        scheduler.report(picked, 0.5, 1, "ckpt-" + std::to_string(picked));
    }
}

/* {"責務": "test_keep_until_two_members_are_scored: 評価済みが2件未満の間は継承しない", "処理": ["1: 1件目の報告でKeepになることを確認する", "2: 初期checkpointが維持されることを確認する"]} */
void test_keep_until_two_members_are_scored() {
    PopulationOptions options;
    PopulationScheduler scheduler(make_space(), options, "init");

    const PopulationDecision first = scheduler.report(0, 0.9, 10, "ckpt-0");
    require(first.action == PopulationAction::Keep, "a single scored member must not exploit");
    require(!first.source_member_id.has_value(), "keep must not name a source");
    require(scheduler.member(1).checkpoint_id == "init", "unscored members keep the initial checkpoint");
}

/* {"責務": "test_bottom_member_inherits_from_top: 下位の個体は上位のcheckpointと設定を受け継ぎ、範囲内で変異する", "処理": ["1: 上位0の結果を報告する", "2: 下位1の結果を報告してExploitになることを確認する", "3: checkpointの参照が上位と一致し、複製されないことを確認する", "4: 設定が範囲内であることを確認する"]} */
void test_bottom_member_inherits_from_top() {
    const ParameterSpace space = make_space();
    PopulationOptions options;
    options.population_size = 4;
    PopulationScheduler scheduler(space, options, "init");

    scheduler.report(0, 0.9, 10, "ckpt-top");
    const PopulationDecision decision = scheduler.report(1, 0.5, 10, "ckpt-bottom");

    require(decision.action == PopulationAction::Exploit, "the bottom member must exploit");
    require(decision.source_member_id == std::optional<std::size_t>{0}, "the source must be the top member");
    require(decision.checkpoint_id == "ckpt-top", "the bottom member must reference the top checkpoint");
    require(scheduler.member(1).checkpoint_id == "ckpt-top", "the stored checkpoint must be the top one");
    require(scheduler.member(1).exploit_count == 1, "exploit_count must count inheritance");
    require(in_range(decision.values, space), "perturbed values must stay in the range");
    require(same_values(decision.values, scheduler.member(1).values), "the decision must hold the stored values");

    const PopulationDecision top = scheduler.report(0, 0.95, 10, "ckpt-top-2");
    require(top.action == PopulationAction::Keep, "the top member must keep its own setting");
}

/* {"責務": "test_ties_do_not_exploit: 同点の個体の間では継承しない", "処理": ["1: 同じ値を2件報告する", "2: 番号の大きい方もKeepになることを確認する"]} */
void test_ties_do_not_exploit() {
    PopulationOptions options;
    PopulationScheduler scheduler(make_space(), options, "init");

    scheduler.report(0, 0.5, 5, "ckpt-0");
    const PopulationDecision decision = scheduler.report(1, 0.5, 5, "ckpt-1");
    require(decision.action == PopulationAction::Keep, "equal scores must not exploit");
    require(scheduler.member(1).checkpoint_id == "ckpt-1", "a tie keeps the own checkpoint");
}

/* {"責務": "test_long_run_stays_in_range_and_is_reproducible: 多数の報告で範囲と再現性を確認する", "処理": ["1: 同じseedと同じ報告列で2つの進化を進める", "2: 判断と設定が一致することを確認する", "3: 全個体の設定が範囲内であることを確認する"]} */
void test_long_run_stays_in_range_and_is_reproducible() {
    const ParameterSpace space = make_space();
    PopulationOptions options;
    options.population_size = 5;
    options.seed = 20261223;
    options.resample_probability = 0.5;
    PopulationScheduler first(space, options, "init");
    PopulationScheduler second(space, options, "init");

    for (std::size_t step = 0; step < 300; ++step) {
        const std::size_t picked = first.next_member();
        require(picked == second.next_member(), "sequential selection must be reproducible");
        /* 結果は決定的な列から作る（個体ごとに異なる値になる） */
        const double score = static_cast<double>((step * 37 + picked * 11) % 101) / 100.0;
        const std::string checkpoint = "ckpt-" + std::to_string(step);
        const PopulationDecision a = first.report(picked, score, 1, checkpoint);
        const PopulationDecision b = second.report(picked, score, 1, checkpoint);
        require(a.action == b.action && same_values(a.values, b.values) && a.checkpoint_id == b.checkpoint_id,
                "the same seed and reports must give the same decision");
        require(in_range(a.values, space), "values must stay in the range over many exploits");
    }
    for (const auto& member : first.members())
        require(in_range(member.values, space), "every member must stay in the range");
}

/* {"責務": "test_invalid_inputs_are_rejected: 不正な設定と報告を拒否する", "処理": ["1: 個体数・割合・係数・確率の範囲外を拒否する", "2: 報告の値・step・checkpoint・個体番号の不正を拒否する"]} */
void test_invalid_inputs_are_rejected() {
    const ParameterSpace space = make_space();
    auto make = [&](const PopulationOptions& options) { return PopulationScheduler(space, options, "init"); };

    PopulationOptions small;
    small.population_size = 1;
    expect_throw<std::invalid_argument>([&] { make(small); }, "population of 1 must be rejected");

    PopulationOptions large;
    large.population_size = kadoka::tuning::kMaxPopulationSize + 1;
    expect_throw<std::invalid_argument>([&] { make(large); }, "population above the limit must be rejected");

    PopulationOptions half;
    half.truncation_ratio = 0.6;
    expect_throw<std::invalid_argument>([&] { make(half); }, "truncation ratio above 0.5 must be rejected");

    PopulationOptions nan_ratio;
    nan_ratio.truncation_ratio = std::numeric_limits<double>::quiet_NaN();
    expect_throw<std::invalid_argument>([&] { make(nan_ratio); }, "NaN truncation ratio must be rejected");

    PopulationOptions zero_factor;
    zero_factor.perturb_low = 0.0;
    expect_throw<std::invalid_argument>([&] { make(zero_factor); }, "zero perturb factor must be rejected");

    PopulationOptions bad_probability;
    bad_probability.resample_probability = 1.5;
    expect_throw<std::invalid_argument>([&] { make(bad_probability); }, "probability above 1 must be rejected");

    PopulationScheduler scheduler(space, PopulationOptions{}, "init");
    expect_throw<std::invalid_argument>([&] { scheduler.report(0, std::numeric_limits<double>::infinity(), 1, "c"); },
                                        "infinite score must be rejected");
    expect_throw<std::invalid_argument>([&] { scheduler.report(0, 0.1, 0, "c"); }, "zero steps must be rejected");
    expect_throw<std::invalid_argument>([&] { scheduler.report(0, 0.1, 1, ""); },
                                        "empty checkpoint id must be rejected");
    expect_throw<std::out_of_range>([&] { scheduler.report(99, 0.1, 1, "c"); }, "unknown member must be rejected");
    expect_throw<std::out_of_range>([&] { scheduler.member(99); }, "unknown member lookup must be rejected");
}

/* {
  "責務": "test_default_learning_space_is_valid: 既定の探索空間が9項目で、個体の変異が範囲内に収まることを確認する",
  "処理": ["1: validate_space の通過と項目名の順を確認する", "2: 既定の空間で個体を進化させ、全個体の値が範囲内か確認する"],
  "引数": {},
  "戻り値": "なし",
  "エラー": "条件が偽ならruntime_error"
} */
void test_default_learning_space_is_valid() {
    const ParameterSpace space = kadoka::tuning::default_learning_space();
    kadoka::tuning::validate_space(space);
    const std::vector<std::string> expected = {"learning_rate",     "entropy_coef", "replay_mix",
                                               "search_budget",     "exploration",  "loss_weight_policy",
                                               "loss_weight_value", "td_lambda",    "distillation_weight"};
    require(space.parameters.size() == expected.size(), "default space must have nine learning settings");
    for (std::size_t i = 0; i < expected.size(); ++i)
        require(space.parameters[i].name == expected[i], "default space must keep the documented order");

    PopulationOptions options;
    options.population_size = 4;
    options.seed = 20261224;
    options.resample_probability = 0.5;
    PopulationScheduler scheduler(space, options, "init");
    for (std::size_t step = 0; step < 100; ++step) {
        const std::size_t picked = scheduler.next_member();
        const double score = static_cast<double>((step * 13 + picked * 7) % 29) / 29.0;
        scheduler.report(picked, score, 1, "ckpt-" + std::to_string(step));
    }
    for (const auto& member : scheduler.members())
        require(in_range(member.values, space), "default learning settings must stay in range");
}

} /* namespace */

int main() {
    try {
        test_default_learning_space_is_valid();
        test_sequential_selection_is_round_robin();
        test_keep_until_two_members_are_scored();
        test_bottom_member_inherits_from_top();
        test_ties_do_not_exploit();
        test_long_run_stays_in_range_and_is_reproducible();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_population_training_test: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
