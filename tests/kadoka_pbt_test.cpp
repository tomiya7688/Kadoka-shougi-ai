#include "kadoka/pbt/pbt.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pbt::MemberAction;
using kadoka::pbt::MemberScore;
using kadoka::pbt::MemberState;
using kadoka::pbt::PerturbationPolicy;
using kadoka::pbt::SegmentResult;
using kadoka::pbt::SegmentTrainer;
using kadoka::pbt::StopPolicy;
using kadoka::tuning::ParameterSpace;
using kadoka::tuning::ParameterSpec;
using kadoka::tuning::ParameterValue;

/*
{
  "責務": { "require": "条件が偽なら失敗理由を付けて例外を送出する" },
  "処理": ["条件が偽なら runtime_error を送出する"],
  "引数": {
    "condition": "期待する条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "エラー": { "runtime_error": "条件が偽" }
}
*/
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "expect_invalid": "処理が invalid_argument を送出することを確認する" },
  "処理": ["関数を実行し、invalid_argument なら成功とする", "例外が無い、または別の例外なら失敗とする"],
  "引数": {
    "message": "失敗理由",
    "action": "確認する処理"
  },
  "戻り値": {},
  "エラー": { "runtime_error": "invalid_argument 以外、または例外が無い" }
}
*/
template <typename Action> void expect_invalid(const std::string& message, Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

ParameterSpace make_space() {
    // 学習率、エントロピー係数、損失の重みを想定した3つのパラメータ。
    ParameterSpace space;
    space.parameters.push_back(ParameterSpec{"learning_rate", 0.0001, 0.1, 1});
    space.parameters.push_back(ParameterSpec{"entropy", 0.0, 1.0, 1});
    space.parameters.push_back(ParameterSpec{"loss_weight", 0.0, 2.0, 1});
    return space;
}

std::vector<ParameterValue> make_values(double learning_rate, double entropy, double loss_weight) {
    return {ParameterValue{"learning_rate", learning_rate}, ParameterValue{"entropy", entropy},
            ParameterValue{"loss_weight", loss_weight}};
}

/*
{
  "責務": { "FakeTrainer": "テスト用の学習口。評価値を個体の学習率から決め、呼ばれた順番を記録する" },
  "フィールド": {
    "calls": "run_segment が呼ばれた個体の識別子（呼ばれた順）",
    "scores": "個体の識別子から評価値への対応"
  },
  "処理": ["個体の識別子に応じた評価値と参照を返す"]
}
*/
class FakeTrainer final : public SegmentTrainer {
  public:
    mutable std::vector<std::size_t> calls;
    std::vector<double> scores;

    /*
    {
      "責務": { "run_segment": "個体の識別子に対応する評価値と、学習済みの参照を返す" },
      "処理": ["呼び出し順を記録する", "個体の識別子の評価値を返す", "参照に学習ステップ数を含める"],
      "引数": {
        "member": "学習する個体",
        "steps": "学習するステップ数"
      },
      "戻り値": { "result": "学習後の参照と評価値" }
    }
    */
    SegmentResult run_segment(const MemberState& member, std::size_t steps) const override {
        calls.push_back(member.member_id);
        SegmentResult result;
        result.objective = scores.at(member.member_id);
        result.checkpoint_ref = member.checkpoint_ref + "+" + std::to_string(steps);
        return result;
    }
};

// 1: 評価値が同点の個体の並びと、交代の対を検証する。
void test_plan_exploit_pairs_worst_with_best() {
    std::vector<MemberScore> members = {{0, 0.5}, {1, 0.9}, {2, 0.1}, {3, 0.7}};
    const auto exploits = kadoka::pbt::plan_exploit(members, 0.5);
    require(exploits.size() == 2, "交代の件数は個体数の半分の割合で2件のはず");
    // 最下位（2）は最上位（1）と組む。次の下位（0）は次の上位（3）と組む。
    require(exploits[0].target_member_id == 2 && exploits[0].source_member_id == 1, "最下位は最上位から複製されるはず");
    require(exploits[1].target_member_id == 0 && exploits[1].source_member_id == 3,
            "次の下位は次の上位から複製されるはず");
}

void test_plan_exploit_tie_break_is_deterministic() {
    // 同点は識別子が小さい方を上位にする。
    std::vector<MemberScore> members = {{5, 0.3}, {2, 0.3}, {9, 0.1}, {7, 0.9}};
    const auto exploits = kadoka::pbt::plan_exploit(members, 0.25);
    require(exploits.size() == 1, "割合0.25で4個体なら1件のはず");
    require(exploits[0].target_member_id == 9 && exploits[0].source_member_id == 7,
            "同点の並びに依存せず最下位と最上位が選ばれるはず");

    // 同点の上位が2件ある時は、識別子の小さい方が先に複製元になる。
    std::vector<MemberScore> tied = {{4, 0.5}, {1, 0.5}, {3, 0.0}, {8, 0.0}};
    const auto tied_exploits = kadoka::pbt::plan_exploit(tied, 0.5);
    require(tied_exploits.size() == 2, "割合0.5で4個体なら2件のはず");
    require(tied_exploits[0].source_member_id == 1, "同点の上位は識別子が小さい方が先のはず");
    require(tied_exploits[1].source_member_id == 4, "次の上位は残りの識別子のはず");
}

void test_plan_exploit_no_swap_when_small() {
    require(kadoka::pbt::plan_exploit(std::vector<MemberScore>{{0, 1.0}}, 0.5).empty(), "個体が1つなら交代は無いはず");
    // 4個体で割合0.2なら件数は floor(0.8) = 0 になる。
    std::vector<MemberScore> four = {{0, 1.0}, {1, 0.0}, {2, 0.5}, {3, 0.2}};
    require(kadoka::pbt::plan_exploit(four, 0.2).empty(), "件数が0なら交代は無いはず");
    require(kadoka::pbt::plan_exploit(std::vector<MemberScore>{}, 0.5).empty(), "空の個体なら交代は無いはず");
}

void test_plan_exploit_rejects_invalid_input() {
    expect_invalid("割合0は拒否するはず",
                   [] { kadoka::pbt::plan_exploit(std::vector<MemberScore>{{0, 1.0}, {1, 0.0}}, 0.0); });
    expect_invalid("割合0.6は上位と下位が重なるため拒否するはず",
                   [] { kadoka::pbt::plan_exploit(std::vector<MemberScore>{{0, 1.0}, {1, 0.0}}, 0.6); });
    expect_invalid("評価値NaNは拒否するはず", [] {
        kadoka::pbt::plan_exploit(std::vector<MemberScore>{{0, std::numeric_limits<double>::quiet_NaN()}, {1, 0.0}},
                                  0.5);
    });
    expect_invalid("識別子の重複は拒否するはず",
                   [] { kadoka::pbt::plan_exploit(std::vector<MemberScore>{{3, 1.0}, {3, 0.0}}, 0.5); });
}

void test_population_median() {
    std::vector<MemberScore> odd = {{0, 3.0}, {1, 1.0}, {2, 2.0}};
    require(kadoka::pbt::population_median(odd) == 2.0, "奇数個の中央値は中央の値のはず");
    std::vector<MemberScore> even = {{0, 4.0}, {1, 1.0}, {2, 2.0}, {3, 3.0}};
    require(kadoka::pbt::population_median(even) == 2.5, "偶数個の中央値は中央2つの平均のはず");
    expect_invalid("空の個体の中央値は拒否するはず",
                   [] { kadoka::pbt::population_median(std::vector<MemberScore>{}); });
}

void test_member_action_stop_and_budget() {
    const StopPolicy policy{2, 10};
    // 猶予の前は中央値を下回っても打ち切らない。
    require(kadoka::pbt::decide_member_action(1, 0.1, 0.5, policy) == MemberAction::Continue, "猶予の前は継続のはず");
    require(kadoka::pbt::decide_member_action(2, 0.1, 0.5, policy) == MemberAction::StopEarly,
            "猶予後で中央値未満なら打ち切るはず");
    require(kadoka::pbt::decide_member_action(2, 0.5, 0.5, policy) == MemberAction::Continue,
            "中央値と同じなら打ち切らないはず");
    require(kadoka::pbt::decide_member_action(10, 0.9, 0.5, policy) == MemberAction::BudgetExhausted,
            "上限に達したら上限到達とするはず");
    expect_invalid("上限0は拒否するはず", [] { kadoka::pbt::decide_member_action(0, 0.0, 0.0, StopPolicy{0, 0}); });
    expect_invalid("猶予が上限を超えるなら拒否するはず",
                   [] { kadoka::pbt::decide_member_action(0, 0.0, 0.0, StopPolicy{5, 3}); });
}

void test_perturb_is_deterministic_and_in_range() {
    const ParameterSpace space = make_space();
    const auto current = make_values(0.05, 0.5, 1.9);
    const PerturbationPolicy policy{};
    const auto first = kadoka::pbt::perturb_values(space, current, policy, 42);
    const auto second = kadoka::pbt::perturb_values(space, current, policy, 42);
    require(first.size() == current.size(), "摂動後の個数は元と同じはず");
    for (std::size_t i = 0; i < first.size(); ++i) {
        require(first[i].name == current[i].name, "摂動後の名前は空間の順のはず");
        require(first[i].value == second[i].value, "同じseedなら同じ結果のはず");
        require(first[i].value >= space.parameters[i].min && first[i].value <= space.parameters[i].max,
                "摂動後の値は探索範囲内のはず");
    }
    // 上限付近の値は、倍率が1を超えても上限に丸められる。
    const auto clamped = kadoka::pbt::perturb_values(space, make_values(0.1, 1.0, 2.0), PerturbationPolicy{{1.2}}, 7);
    require(clamped[0].value == 0.1 && clamped[1].value == 1.0 && clamped[2].value == 2.0,
            "倍率で範囲外へ出た値は上限に丸めるはず");
}

void test_perturb_zero_stays_zero_and_rejects_bad_input() {
    const ParameterSpace space = make_space();
    const auto result = kadoka::pbt::perturb_values(space, make_values(0.01, 0.0, 0.0), PerturbationPolicy{}, 3);
    require(result[1].value == 0.0 && result[2].value == 0.0, "0の既定値は0のままのはず");

    expect_invalid("倍率が空は拒否するはず",
                   [&] { kadoka::pbt::perturb_values(space, make_values(0.01, 0.1, 0.1), PerturbationPolicy{{}}, 1); });
    expect_invalid("倍率0は拒否するはず", [&] {
        kadoka::pbt::perturb_values(space, make_values(0.01, 0.1, 0.1), PerturbationPolicy{{0.0}}, 1);
    });
    expect_invalid("設定の名前が空間と違えば拒否するはず", [&] {
        std::vector<ParameterValue> wrong = make_values(0.01, 0.1, 0.1);
        wrong[0].name = "unknown";
        kadoka::pbt::perturb_values(space, wrong, PerturbationPolicy{}, 1);
    });
    expect_invalid("範囲外の設定は拒否するはず",
                   [&] { kadoka::pbt::perturb_values(space, make_values(0.5, 0.1, 0.1), PerturbationPolicy{}, 1); });
}

void test_inherit_copies_winner_values() {
    const ParameterSpace space = make_space();
    const auto winner = make_values(0.02, 0.3, 1.1);
    const auto copied = kadoka::pbt::inherit_values(space, winner);
    require(copied.size() == winner.size(), "複製後の個数は元と同じはず");
    for (std::size_t i = 0; i < copied.size(); ++i) {
        require(copied[i].name == winner[i].name && copied[i].value == winner[i].value,
                "複製は勝った個体の設定と一致するはず");
    }
    expect_invalid("空間と一致しない設定の複製は拒否するはず", [&] {
        kadoka::pbt::inherit_values(space, std::vector<ParameterValue>{ParameterValue{"entropy", 0.1}});
    });
}

void test_run_generation_sequential_and_inherits() {
    const ParameterSpace space = make_space();
    std::vector<MemberState> members;
    for (std::size_t id = 0; id < 4; ++id) {
        MemberState state;
        state.member_id = id;
        state.checkpoint_ref = "ckpt" + std::to_string(id);
        state.values = make_values(0.01 * static_cast<double>(id + 1), 0.2, 1.0);
        members.push_back(state);
    }

    FakeTrainer trainer;
    // 個体1が最良、個体3が最悪。
    trainer.scores = {0.4, 0.9, 0.5, 0.1};
    const auto plan = kadoka::pbt::run_generation(trainer, members, space, 5, 0.25, PerturbationPolicy{}, 99);

    // 学習は識別子の順に1件ずつ呼ばれる。
    require(trainer.calls == std::vector<std::size_t>({0, 1, 2, 3}), "学習は順次に呼ばれるはず");
    require(plan.scores.size() == 4 && plan.scores[1].objective == 0.9, "評価値は入力の順に入るはず");

    require(plan.exploits.size() == 1, "割合0.25で4個体なら1件の交代のはず");
    require(plan.exploits[0].target_member_id == 3 && plan.exploits[0].source_member_id == 1,
            "最悪の個体が最良の個体から複製されるはず");

    require(plan.next_states.size() == 4, "次世代の個体数は入力と同じはず");
    // 交代されなかった個体は自分の参照と設定を保ち、学習ステップ数だけ進む。
    require(plan.next_states[0].checkpoint_ref == "ckpt0+5", "交代されない個体は自分の参照を保つはず");
    require(plan.next_states[0].steps_done == 5, "学習ステップ数は進むはず");
    require(plan.next_states[0].values[0].value == members[0].values[0].value, "交代されない個体の設定は変えないはず");
    // 交代された個体は勝った個体の参照と学習ステップ数を引き継ぐ。
    require(plan.next_states[3].checkpoint_ref == "ckpt1+5", "交代された個体は勝者の参照を引き継ぐはず");
    require(plan.next_states[3].steps_done == 5, "交代された個体は勝者のステップ数を引き継ぐはず");
    // 設定は勝者の値に既定の倍率（0.8 か 1.2）を掛けたもので、範囲内に収まる。
    kadoka::pbt::validate_values(space, plan.next_states[3].values);
    const auto& winner_values = members[1].values;
    for (std::size_t i = 0; i < winner_values.size(); ++i) {
        const double ratio = plan.next_states[3].values[i].value / winner_values[i].value;
        require(std::abs(ratio - 0.8) < 1e-9 || std::abs(ratio - 1.2) < 1e-9,
                "交代された個体の設定は勝者の値に既定の倍率を掛けたものになるはず");
    }
}

void test_run_generation_rejects_bad_input_before_training() {
    const ParameterSpace space = make_space();
    FakeTrainer trainer;
    trainer.scores = {0.1, 0.2};
    std::vector<MemberState> members(2);
    members[0].member_id = 0;
    members[0].values = make_values(0.01, 0.1, 0.1);
    members[1].member_id = 1;
    members[1].values = make_values(0.02, 0.2, 0.2);

    expect_invalid("学習ステップ0は拒否するはず",
                   [&] { kadoka::pbt::run_generation(trainer, members, space, 0, 0.5, PerturbationPolicy{}, 1); });
    expect_invalid("個体が空は拒否するはず", [&] {
        kadoka::pbt::run_generation(trainer, std::vector<MemberState>{}, space, 1, 0.5, PerturbationPolicy{}, 1);
    });
    std::vector<MemberState> duplicated = members;
    duplicated[1].member_id = 0;
    expect_invalid("識別子の重複は拒否するはず",
                   [&] { kadoka::pbt::run_generation(trainer, duplicated, space, 1, 0.5, PerturbationPolicy{}, 1); });
    expect_invalid("割合が範囲外なら拒否するはず",
                   [&] { kadoka::pbt::run_generation(trainer, members, space, 1, 0.9, PerturbationPolicy{}, 1); });
    require(trainer.calls.empty(), "入力の検査に失敗したら学習を呼ばないはず");
}

} // namespace

int main() {
    try {
        test_plan_exploit_pairs_worst_with_best();
        test_plan_exploit_tie_break_is_deterministic();
        test_plan_exploit_no_swap_when_small();
        test_plan_exploit_rejects_invalid_input();
        test_population_median();
        test_member_action_stop_and_budget();
        test_perturb_is_deterministic_and_in_range();
        test_perturb_zero_stays_zero_and_rejects_bad_input();
        test_inherit_copies_winner_values();
        test_run_generation_sequential_and_inherits();
        test_run_generation_rejects_bad_input_before_training();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_pbt_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_pbt_test passed\n";
    return 0;
}
