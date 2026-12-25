#include "kadoka/return_conditioning/return_conditioning.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::return_conditioning::build_samples;
using kadoka::return_conditioning::compute_return_to_go;
using kadoka::return_conditioning::DataSourceKind;
using kadoka::return_conditioning::ReturnConditionedSample;
using kadoka::return_conditioning::ReturnConditionedTable;
using kadoka::return_conditioning::SamplingPolicy;
using kadoka::return_conditioning::Step;
using kadoka::return_conditioning::TargetAdjuster;
using kadoka::return_conditioning::Trajectory;

/*
{
  "責務": {
    "require": "Releaseでも回帰条件を評価し、失敗理由を報告する"
  },
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "エラー": {
    "std::runtime_error": "期待条件が偽の場合"
  }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "near": "2つの実数が許容誤差以内で等しいかを返す"
  },
  "引数": {
    "lhs": "比較元",
    "rhs": "比較先"
  },
  "戻り値": {
    "same": "差が 1e-9 以内なら真"
  }
}
*/
bool near(const double lhs, const double rhs) {
    return std::fabs(lhs - rhs) < 1e-9;
}

/*
{
  "責務": {
    "make_step": "局面・指した手・合法手・報酬から1手分の記録を作る"
  },
  "引数": {
    "state": "局面の鍵",
    "move": "指した手",
    "legal": "合法手",
    "reward": "報酬"
  },
  "戻り値": {
    "step": "作った1手分の記録"
  }
}
*/
Step make_step(const std::string& state, const std::string& move, const std::vector<std::string>& legal,
               const double reward) {
    Step step;
    step.state_key = state;
    step.move_usi = move;
    step.legal_moves = legal;
    step.reward = reward;
    return step;
}

/*
{
  "責務": {
    "make_sample": "表へ取り込む sample を作る"
  },
  "引数": {
    "state": "局面の鍵",
    "action": "選んだ手",
    "return_to_go": "条件の return",
    "weight": "重み"
  },
  "戻り値": {
    "sample": "作った sample"
  }
}
*/
ReturnConditionedSample make_sample(const std::string& state, const std::string& action, const double return_to_go,
                                    const double weight) {
    ReturnConditionedSample sample;
    sample.trajectory_id = "t";
    sample.state_key = state;
    sample.legal_moves = {action};
    sample.action = action;
    sample.return_to_go = return_to_go;
    sample.weight = weight;
    return sample;
}

/*
{
  "責務": {
    "test_return_to_go": "割引なしと割引ありの return-to-go と入力の検査を確かめる"
  },
  "処理": [
    "割引なしの後ろからの和を確かめる",
    "割引ありの値を確かめる",
    "空の入力・不正な割引率・有限でない報酬を拒否することを確かめる"
  ]
}
*/
void test_return_to_go() {
    const std::vector<double> rewards{1.0, 2.0, 3.0};
    const auto plain = compute_return_to_go(rewards, 1.0);
    require(near(plain[0], 6.0) && near(plain[1], 5.0) && near(plain[2], 3.0), "gamma=1 の return-to-go が違う");

    const auto discounted = compute_return_to_go(rewards, 0.5);
    require(near(discounted[2], 3.0) && near(discounted[1], 3.5) && near(discounted[0], 2.75),
            "gamma=0.5 の return-to-go が違う");

    require(compute_return_to_go(std::vector<double>{}, 0.9).empty(), "空の報酬は空を返すべき");

    bool rejected = false;
    try {
        (void)compute_return_to_go(rewards, 0.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "gamma=0 は拒否するべき");

    rejected = false;
    try {
        (void)compute_return_to_go(std::vector<double>{std::numeric_limits<double>::quiet_NaN()}, 1.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "有限でない報酬は拒否するべき");
}

/*
{
  "責務": {
    "test_build_samples": "データ源ごとの重み・件数の上限・終局結果の反映・入力の検査を確かめる"
  },
  "処理": [
    "公式リーグの記録は終局結果を最後の手に加えた return-to-go で作られ、重み 1.0 になることを確かめる",
    "外部棋譜は重み 0.2 になり、重みが 0 なら作られないことを確かめる",
    "件数の上限を超えた sample が作られないことを確かめる",
    "不正な記録と重複した識別子を拒否することを確かめる"
  ]
}
*/
void test_build_samples() {
    Trajectory league;
    league.trajectory_id = "league-1";
    league.source = DataSourceKind::league;
    league.steps = {make_step("s0", "a", {"a", "b"}, 0.0), make_step("s1", "b", {"b", "c"}, 1.0)};
    league.outcome = 2.0;

    Trajectory external;
    external.trajectory_id = "external-1";
    external.source = DataSourceKind::external;
    external.steps = {make_step("e0", "a", {"a"}, 0.0)};

    Trajectory randomizer;
    randomizer.trajectory_id = "random-1";
    randomizer.source = DataSourceKind::randomizer;
    randomizer.steps = {make_step("r0", "a", {"a", "b"}, 0.0), make_step("r1", "b", {"b"}, 0.0),
                        make_step("r2", "a", {"a"}, 0.0)};

    const std::vector<Trajectory> trajectories{league, external, randomizer};
    SamplingPolicy policy;
    policy.randomizer.max_samples = 2;
    const auto samples = build_samples(trajectories, policy);

    /* 公式リーグ2件、外部棋譜1件、軽量関数の対局は上限の2件。 */
    require(samples.size() == 5, "sample の件数が上限の計算と違う");
    require(samples[0].trajectory_id == "league-1" && samples[0].action == "a", "入力順が保たれていない");
    require(near(samples[0].return_to_go, 3.0) && near(samples[1].return_to_go, 3.0),
            "終局結果が最後の手の報酬に加わっていない");
    require(near(samples[0].weight, 1.0), "公式リーグの重みが 1.0 ではない");
    require(samples[2].source == DataSourceKind::external && near(samples[2].weight, 0.2),
            "外部棋譜の重みの上限が 0.2 ではない");
    require(samples[3].source == DataSourceKind::randomizer && near(samples[3].weight, 0.5),
            "軽量関数の対局の重みが 0.5 ではない");

    SamplingPolicy no_external = policy;
    no_external.external.weight = 0.0;
    require(build_samples(trajectories, no_external).size() == 4, "重み 0 の外部棋譜が作られている");

    Trajectory broken = league;
    broken.trajectory_id = "broken";
    broken.steps[0].move_usi = "z";
    bool rejected = false;
    try {
        (void)build_samples(std::vector<Trajectory>{broken}, policy);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "合法手に無い手は拒否するべき");

    rejected = false;
    try {
        (void)build_samples(std::vector<Trajectory>{league, league}, policy);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "重複した trajectory_id は拒否するべき");
}

/*
{
  "責務": {
    "test_table_conditioning": "目標 return を変えると選ばれる手が変わり、合法手と未知の局面を正しく扱うことを確かめる"
  },
  "処理": [
    "高い return の区間では a、低い区間では b が重みの大きい手になるように sample を入れる",
    "目標 return を変えると choose の結果が変わることを確かめる",
    "合法手に無い手しか欄が無い場合と未知の局面は nullopt を返すことを確かめる",
    "同じ重みの手は辞書順で小さい手を選ぶことを確かめる"
  ]
}
*/
void test_table_conditioning() {
    ReturnConditionedTable table(5.0);
    for (int index = 0; index < 3; ++index) {
        table.add(make_sample("s", "a", 10.0, 1.0));
        table.add(make_sample("s", "b", 0.0, 1.0));
    }
    require(table.sample_count() == 6, "sample_count が取り込んだ件数と違う");

    const std::vector<std::string> both{"a", "b"};
    const auto high = table.choose("s", 10.0, both);
    const auto low = table.choose("s", 0.0, both);
    require(high.has_value() && *high == "a", "高い目標 return で a が選ばれない");
    require(low.has_value() && *low == "b", "低い目標 return で b が選ばれない");

    const std::vector<std::string> only_c{"c"};
    require(!table.choose("s", 10.0, only_c).has_value(), "欄の無い合法手しか無い時は nullopt であるべき");
    require(!table.choose("unknown", 10.0, both).has_value(), "未知の局面は nullopt であるべき");

    ReturnConditionedTable tie(1.0);
    tie.add(make_sample("t", "y", 1.0, 1.0));
    tie.add(make_sample("t", "x", 1.0, 1.0));
    const std::vector<std::string> order{"y", "x"};
    const auto chosen = tie.choose("t", 1.0, order);
    require(chosen.has_value() && *chosen == "x", "同点の時は辞書順で小さい手を選ぶべき");

    bool rejected = false;
    try {
        ReturnConditionedTable invalid(0.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "区間幅 0 は拒否するべき");

    rejected = false;
    try {
        table.add(make_sample("s", "a", 0.0, -1.0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "負の重みは拒否するべき");
}

/*
{
  "責務": {
    "test_target_adjuster": "結果からの補正が向きと上下限を守ることを確かめる"
  },
  "処理": [
    "実績が目標を下回ると指示値が上がることを確かめる",
    "実績が目標を上回ると補正値が下がることを確かめる",
    "補正値と指示値が上下限で止まることを確かめる",
    "不正な設定を拒否することを確かめる"
  ]
}
*/
void test_target_adjuster() {
    TargetAdjuster adjuster(0.5, 3.0, 0.0, 10.0);
    require(near(adjuster.command(5.0), 5.0), "補正前の指示値が目標と違う");

    adjuster.observe(5.0, 3.0);
    require(near(adjuster.offset(), 1.0) && near(adjuster.command(5.0), 6.0), "実績不足で指示値が上がらない");

    for (int index = 0; index < 10; ++index)
        adjuster.observe(5.0, 0.0);
    require(near(adjuster.offset(), 3.0), "補正値が上限で止まらない");
    require(near(adjuster.command(9.0), 10.0), "指示値が上限で止まらない");

    adjuster.observe(0.0, 10.0);
    require(near(adjuster.offset(), -2.0), "実績超過で補正値が下がらない");
    require(near(adjuster.command(0.0), 0.0), "指示値が下限で止まらない");

    bool rejected = false;
    try {
        TargetAdjuster invalid(0.0, 1.0, 0.0, 1.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "学習率 0 は拒否するべき");

    rejected = false;
    try {
        TargetAdjuster invalid(0.5, 1.0, 2.0, 1.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "下限が上限より大きい設定は拒否するべき");
}

/*
{
  "責務": {
    "test_adoption": "採用判定が模倣の一致率を根拠にせず、得点率と対局数の下限だけで決まることを検証する"
  },
  "処理": [
    "模倣の一致率が高くても、得点率が0.5以下なら採用しないことを確かめる",
    "得点率が0.5を超え対局数が下限以上なら採用することを確かめる",
    "得点率がちょうど0.5なら採用しないことを確かめる",
    "対局数が下限未満、または対局が無い場合は採用しないことを確かめる",
    "不正な入力を拒否することを確かめる"
  ]
}
*/
void test_adoption() {
    using kadoka::return_conditioning::AdoptionEvidence;
    using kadoka::return_conditioning::judge_adoption;

    const auto strong_imitation_only = judge_adoption(AdoptionEvidence{0.99, 2, 0, 8}, 5);
    require(!strong_imitation_only.adopt, "模倣の一致率が高くても得点率が低ければ採用しないべき");
    require(strong_imitation_only.score_rate == 0.2, "得点率は勝ち1、引き分け0.5、負け0で計算するべき");

    const auto winning = judge_adoption(AdoptionEvidence{0.1, 6, 0, 4}, 10);
    require(winning.adopt, "得点率0.6で対局数が下限以上なら採用するべき");

    const auto with_draws = judge_adoption(AdoptionEvidence{0.0, 3, 2, 0}, 5);
    require(with_draws.adopt, "引き分けを0.5点として得点率0.8で採用するべき");
    require(with_draws.score_rate == 0.8, "引き分けの得点率が一致するべき");

    const auto even = judge_adoption(AdoptionEvidence{0.0, 5, 0, 5}, 10);
    require(!even.adopt, "得点率が0.5ちょうどなら採用しないべき");

    const auto too_few = judge_adoption(AdoptionEvidence{0.0, 9, 0, 0}, 10);
    require(!too_few.adopt, "対局数が下限未満なら採用しないべき");

    const auto no_games = judge_adoption(AdoptionEvidence{0.0, 0, 0, 0}, 1);
    require(!no_games.adopt && no_games.score_rate == 0.0, "対局が無ければ採用しないべき");

    bool rejected = false;
    try {
        (void)judge_adoption(AdoptionEvidence{0.5, 1, 0, 0}, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "下限 0 は拒否するべき");

    rejected = false;
    try {
        (void)judge_adoption(AdoptionEvidence{1.5, 1, 0, 0}, 1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "一致率が1を超える入力は拒否するべき");

    rejected = false;
    try {
        (void)judge_adoption(AdoptionEvidence{std::numeric_limits<double>::quiet_NaN(), 1, 0, 0}, 1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "一致率が NaN の入力は拒否するべき");
}

} /* namespace */

int main() {
    try {
        test_return_to_go();
        test_build_samples();
        test_table_conditioning();
        test_target_adjuster();
        test_adoption();
    } catch (const std::exception& error) {
        std::cerr << "return_conditioning test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "return_conditioning test passed\n";
    return 0;
}
