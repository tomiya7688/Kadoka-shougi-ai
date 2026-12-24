#include "kadoka/rule_belief/belief_metrics.hpp"
#include "kadoka/rule_belief/diversity_scheduler.hpp"
#include "kadoka/rule_belief/experiment_selector.hpp"
#include "kadoka/rule_belief/robust_move.hpp"
#include "kadoka/rule_belief/rule_belief.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::rule_belief::ActionOption;
using kadoka::rule_belief::apply_feedback;
using kadoka::rule_belief::BeliefPolicy;
using kadoka::rule_belief::BeliefSummary;
using kadoka::rule_belief::binary_entropy_bits;
using kadoka::rule_belief::CalibrationSample;
using kadoka::rule_belief::compile_confirmed;
using kadoka::rule_belief::CompiledRuleSet;
using kadoka::rule_belief::DiversityWeights;
using kadoka::rule_belief::evaluate_move_robustness;
using kadoka::rule_belief::expected_calibration_error;
using kadoka::rule_belief::filter_legal;
using kadoka::rule_belief::HypothesisStatus;
using kadoka::rule_belief::nearby_counterfactuals;
using kadoka::rule_belief::OpponentCandidate;
using kadoka::rule_belief::PredictionFeedback;
using kadoka::rule_belief::rank_uncertainties;
using kadoka::rule_belief::RuleBeliefGraph;
using kadoka::rule_belief::RuleHypothesis;
using kadoka::rule_belief::RuleUncertainty;
using kadoka::rule_belief::schedule_opponents;
using kadoka::rule_belief::select_play_or_experiment;
using kadoka::rule_belief::SelectionDecision;
using kadoka::rule_belief::SelectionPolicy;
using kadoka::rule_belief::strategic_information_value;
using kadoka::rule_belief::summarize_beliefs;
using kadoka::rule_belief::WorldScores;

/*
{
  "責務": { "require": "Releaseでも回帰条件を評価し、失敗理由を報告する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "エラー": { "runtime_error": "期待条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "expect_throw": "処理が不正入力として例外を送出することを検査する" },
  "処理": [
    "処理を実行する",
    "invalid_argument か out_of_range が出なければ失敗にする"
  ],
  "引数": {
    "action": "検査する処理",
    "message": "失敗理由"
  },
  "エラー": { "runtime_error": "例外が送出されなかったとき" }
}
*/
template <typename Action> void expect_throw(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    } catch (const std::out_of_range&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "make_graph": "依存関係を持つ検査用graphを作る" },
  "処理": [
    "基礎命題を登録する",
    "基礎命題を前提にする依存命題を登録する"
  ],
  "戻り値": { "graph": "検査用graph" }
}
*/
RuleBeliefGraph make_graph() {
    RuleBeliefGraph graph;
    RuleHypothesis base;
    base.id = "H_base";
    base.kind = "legality";
    graph.add_hypothesis(base);
    RuleHypothesis dependent;
    dependent.id = "H_dep";
    dependent.kind = "legality";
    dependent.depends_on = {"H_base"};
    graph.add_hypothesis(dependent);
    return graph;
}

/*
{
  "責務": { "test_graph_status": "確定・未確定・競合の判定と前提の影響を検査する" },
  "処理": [
    "支持を積んで確定させる",
    "反例で競合になることを確かめる",
    "前提が確定しない限り依存命題は確定しないことを確かめる",
    "不正な登録を拒否することを確かめる"
  ]
}
*/
void test_graph_status() {
    RuleBeliefGraph graph = make_graph();
    require(graph.status("H_base") == HypothesisStatus::Uncertain, "new hypothesis must be uncertain");
    for (int i = 0; i < 5; ++i)
        graph.record_support("H_base");
    require(graph.status("H_base") == HypothesisStatus::Confirmed, "5 supports must confirm base");
    require(graph.confidence("H_base") > 0.85, "confidence must follow Beta(1,1) posterior");
    require(graph.status("H_dep") == HypothesisStatus::Uncertain, "dependent must wait for base evidence");
    for (int i = 0; i < 5; ++i)
        graph.record_support("H_dep");
    require(graph.status("H_dep") == HypothesisStatus::Confirmed, "dependent must confirm after base");
    graph.record_contradiction("H_base");
    require(graph.status("H_base") == HypothesisStatus::Contested, "contradiction must mark contested");
    require(graph.status("H_dep") == HypothesisStatus::Uncertain, "contested prerequisite must block dependent");
    expect_throw(
        [&graph] {
            RuleHypothesis unknown;
            unknown.id = "H_missing";
            unknown.depends_on = {"H_none"};
            graph.add_hypothesis(unknown);
        },
        "unknown dependency must be rejected");
    expect_throw(
        [&graph] {
            RuleHypothesis duplicate;
            duplicate.id = "H_base";
            graph.add_hypothesis(duplicate);
        },
        "duplicate id must be rejected");
}

/*
{
  "責務": { "test_counterexample_update": "反例が証拠更新に使われ、閾値で再学習に戻ることを検査する" },
  "処理": [
    "予測と環境の食い違いを反例として返すことを確かめる",
    "閾値件数の反例で未確定へ戻ることを確かめる"
  ]
}
*/
void test_counterexample_update() {
    RuleBeliefGraph graph = make_graph();
    PredictionFeedback feedback;
    feedback.sample_id = "s1";
    feedback.state_key = "state-a";
    feedback.action_key = "move-x";
    feedback.observed_legal = false;
    feedback.predicted_legal = {{"H_base", true}, {"H_dep", false}};
    const auto counterexamples = apply_feedback(graph, feedback);
    require(counterexamples.size() == 1, "only the mismatching hypothesis must become a counterexample");
    require(counterexamples[0].hypothesis_id == "H_base", "counterexample must name H_base");
    require(counterexamples[0].predicted && !counterexamples[0].observed,
            "counterexample must keep prediction and observation");
    require(graph.hypothesis("H_base").contradictions == 1, "contradiction must be recorded");
    require(graph.hypothesis("H_dep").support == 1, "matching prediction must count as support");
    expect_throw(
        [&graph] {
            PredictionFeedback unknown;
            unknown.predicted_legal = {{"H_none", true}};
            apply_feedback(graph, unknown);
        },
        "unknown hypothesis in feedback must be rejected");

    BeliefPolicy policy;
    policy.reopen_contradictions = 3;
    RuleBeliefGraph reopen_graph(policy);
    RuleHypothesis rule;
    rule.id = "H_rule";
    rule.kind = "legality";
    reopen_graph.add_hypothesis(rule);
    for (int i = 0; i < 5; ++i)
        reopen_graph.record_support("H_rule");
    require(reopen_graph.status("H_rule") == HypothesisStatus::Confirmed,
            "rule must be confirmed before variant change");
    for (int i = 0; i < 3; ++i)
        reopen_graph.record_contradiction("H_rule");
    require(reopen_graph.hypothesis("H_rule").reopen_count == 1, "reaching threshold must reopen the rule");
    require(reopen_graph.hypothesis("H_rule").support == 0, "reopen must discard old support");
    require(reopen_graph.status("H_rule") == HypothesisStatus::Uncertain, "reopened rule must be uncertain");
}

/*
{
  "責務": { "test_compiler": "確定命題だけがコンパイルされ、判断不能時はnulloptになることを検査する" },
  "処理": [
    "確定命題を関数付きでコンパイルする",
    "違法判定が優先されることを確かめる",
    "未コンパイルがあればnulloptになることを確かめる"
  ]
}
*/
void test_compiler() {
    RuleBeliefGraph graph;
    for (const char* id : {"H_a", "H_b"}) {
        RuleHypothesis hypothesis;
        hypothesis.id = id;
        hypothesis.kind = "legality";
        graph.add_hypothesis(hypothesis);
    }
    for (int i = 0; i < 5; ++i)
        graph.record_support("H_a");
    std::map<std::string, std::function<bool(const std::string&)>> implementations;
    implementations["H_a"] = [](const std::string& action) { return action != "forbidden"; };
    implementations["H_b"] = [](const std::string&) { return true; };
    const CompiledRuleSet compiled = compile_confirmed(graph, "legality", implementations);
    require(compiled.programs.size() == 1 && compiled.programs.count("H_a") == 1,
            "only confirmed H_a must be compiled");
    require(compiled.uncovered_ids == std::vector<std::string>{"H_b"}, "uncertain H_b must stay uncovered");
    require(!filter_legal(compiled, "forbidden").value_or(true), "compiled rule must reject illegal action");
    require(!filter_legal(compiled, "move-x").has_value(), "uncovered rule must make the result unknown");

    for (int i = 0; i < 5; ++i)
        graph.record_support("H_b");
    const CompiledRuleSet all = compile_confirmed(graph, "legality", implementations);
    require(all.uncovered_ids.empty(), "all confirmed rules must be covered");
    require(filter_legal(all, "move-x") == std::optional<bool>(true), "fully covered legal action must be true");
}

/*
{
  "責務": { "test_nearby_counterfactuals": "反例の近傍の反事実が近い順・決定的に選ばれることを検査する" },
  "処理": [
    "元の行動を除外することを確かめる",
    "同距離は行動ID順になることを確かめる",
    "負の距離を拒否することを確かめる"
  ]
}
*/
void test_nearby_counterfactuals() {
    const std::vector<std::pair<std::string, int>> neighbors = {
        {"move-a", 2}, {"move-b", 1}, {"move-c", 1}, {"move-d", 0}};
    const auto actions = nearby_counterfactuals("move-d", neighbors, 3);
    require(actions == std::vector<std::string>({"move-b", "move-c", "move-a"}),
            "nearest actions must be ordered by distance then id, excluding the original");
    expect_throw([] { nearby_counterfactuals("x", {{"y", -1}}, 1); }, "negative distance must be rejected");
}

/*
{
  "責務": { "test_siv": "SIVの式と高い未知からの順位付けを検査する" },
  "処理": [
    "期待改善をコストで割った値になることを確かめる",
    "SIV降順に並ぶことを確かめる",
    "コスト0を拒否することを確かめる"
  ]
}
*/
void test_siv() {
    RuleUncertainty cheap{"H_cheap", 0.2, 0.5};
    RuleUncertainty costly{"H_costly", 0.4, 4.0};
    require(std::fabs(strategic_information_value(cheap) - 0.4) < 1e-12, "SIV must be gain divided by cost");
    const auto ranked = rank_uncertainties({costly, cheap});
    require(ranked.size() == 2 && ranked[0].first == "H_cheap", "higher SIV must be ranked first");
    expect_throw([] { strategic_information_value({"H_zero", 0.1, 0.0}); }, "zero discovery cost must be rejected");
}

/*
{
  "責務": { "test_play_experiment": "PlayとExperimentが区別して評価されることを検査する" },
  "処理": [
    "損失0で情報のある行動はPlayとして扱うことを確かめる",
    "予算内の小さな損失で情報を取る行動はExperimentになることを確かめる",
    "予算超過や情報不足はPlayになることを確かめる"
  ]
}
*/
void test_play_experiment() {
    const std::map<std::string, double> siv = {{"H1", 0.5}, {"H2", 0.5}};
    ActionOption best{"best", 1.0, {{"H1", "legal"}, {"H2", "legal"}}};
    ActionOption probe{"probe", 0.97, {{"H1", "legal"}, {"H2", "illegal"}}};
    ActionOption expensive{"expensive", 0.5, {{"H1", "legal"}, {"H2", "illegal"}}};
    ActionOption dull{"dull", 0.99, {{"H1", "legal"}, {"H2", "legal"}}};

    SelectionPolicy policy;
    policy.experiment_loss_budget = 0.05;
    policy.min_information = 0.1;

    SelectionDecision decision = select_play_or_experiment({best, probe, expensive, dull}, siv, policy);
    require(decision.kind == SelectionDecision::Kind::Experiment, "small loss probe must be chosen as experiment");
    require(decision.action_key == "probe", "probe must distinguish H1 and H2");
    require(decision.information_score == 0.5, "information must be the SIV mean of the separated pair");

    SelectionDecision play = select_play_or_experiment({best, dull}, siv, policy);
    require(play.kind == SelectionDecision::Kind::Play && play.action_key == "best",
            "no informative option must give play");

    ActionOption informative_best{"a_info", 1.0, {{"H1", "legal"}, {"H2", "illegal"}}};
    ActionOption plain{"b_plain", 0.99, {{"H1", "legal"}, {"H2", "legal"}}};
    SelectionDecision zero_loss = select_play_or_experiment({informative_best, plain}, siv, policy);
    require(zero_loss.kind == SelectionDecision::Kind::Play, "zero-loss informative move must be evaluated as play");
    require(zero_loss.action_key == "a_info" && zero_loss.strategic_loss == 0.0, "best play must keep zero loss");
    require(zero_loss.information_score == 0.5, "play must still report the information it carries");

    SelectionDecision over_budget = select_play_or_experiment({best, expensive}, siv, policy);
    require(over_budget.kind == SelectionDecision::Kind::Play, "loss above budget must not be an experiment");

    expect_throw([&policy] { select_play_or_experiment({}, {}, policy); }, "empty options must be rejected");
}

/*
{
  "責務": { "test_diversity": "レーティングではなく多様性指標で相手が選ばれ、未見の相手が除外されることを検査する" },
  "処理": [
    "新奇性の高い弱い相手が選ばれることを確かめる",
    "held_outが選ばれないことを確かめる",
    "同点はID順になることを確かめる"
  ]
}
*/
void test_diversity() {
    OpponentCandidate strong{"champion", false, 0.1, 0.1, 0.1, 0.1, 0.0, 0.9, 0.1};
    OpponentCandidate weird{"odd_specialist", false, 0.9, 0.8, 0.9, 0.7, 0.9, 0.2, 0.9};
    OpponentCandidate held{"held_out", true, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0};
    OpponentCandidate tie_b{"tie_b", false, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5};
    OpponentCandidate tie_a{"tie_a", false, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5};
    DiversityWeights weights;
    const auto picked = schedule_opponents({strong, weird, held, tie_b, tie_a}, weights, 2);
    require(picked == std::vector<std::string>({"odd_specialist", "tie_a"}),
            "novelty must beat strength, held-out must be excluded, and ties must use id order");
    expect_throw([&weights] { schedule_opponents({}, weights, 0); }, "count zero must be rejected");
    OpponentCandidate bad{"bad", false, 1.5, 0, 0, 0, 0, 0, 0};
    expect_throw([&weights, &bad] { schedule_opponents({bad}, weights, 1); }, "metric outside [0,1] must be rejected");
}

/*
{
  "責務": { "test_move_robustness": "命題間で評価がぶれる手と頑健な手を区別し、不正な入力を拒否する" },
  "処理": [
    "最悪値の高い頑健な手が先頭になることを確かめる",
    "ばらつきが閾値を超える手が命題に敏感と印されることを確かめる",
    "空の一覧、命題IDの重複、行動集合の不一致、非有限値、負の閾値を拒否する"
  ]
}
*/
void test_move_robustness() {
    WorldScores world_a{"h_a", {{"steady", 0.5}, {"gamble", 0.9}, {"tie_b", 0.2}}};
    WorldScores world_b{"h_b", {{"steady", 0.5}, {"gamble", 0.1}, {"tie_b", 0.2}}};
    const auto ranked = evaluate_move_robustness({world_a, world_b}, 0.2);
    require(ranked.size() == 3, "every action must be ranked");
    require(ranked[0].action_key == "steady" && ranked[0].worst_value == 0.5 && !ranked[0].hypothesis_sensitive,
            "the action with the best worst-case value must come first and be robust");
    require(ranked[1].action_key == "tie_b" && ranked[1].spread == 0.0,
            "equal worst-case values must be ordered by action id");
    require(ranked[2].action_key == "gamble" && ranked[2].hypothesis_sensitive && ranked[2].spread > 0.7,
            "a large spread across hypotheses must mark the move as hypothesis-sensitive");
    require(std::abs(ranked[2].mean_value - 0.5) < 1e-12, "mean must be the average over worlds");
    expect_throw([] { evaluate_move_robustness({}, 0.1); }, "empty worlds must be rejected");
    expect_throw([&world_a] { evaluate_move_robustness({world_a, world_a}, 0.1); },
                 "duplicate hypothesis ids must be rejected");
    WorldScores missing{"h_c", {{"steady", 0.5}}};
    expect_throw([&world_a, &missing] { evaluate_move_robustness({world_a, missing}, 0.1); },
                 "different action sets must be rejected");
    WorldScores nan_world{"h_d", {{"steady", std::nan("")}, {"gamble", 0.1}, {"tie_b", 0.2}}};
    expect_throw([&world_a, &nan_world] { evaluate_move_robustness({world_a, nan_world}, 0.1); },
                 "non-finite values must be rejected");
    expect_throw([&world_a, &world_b] { evaluate_move_robustness({world_a, world_b}, -0.1); },
                 "negative threshold must be rejected");
}

} /* namespace */

/*
{
  "責務": { "test_belief_metrics": "要約の件数・エントロピー・反例数と、較正誤差の計算・不正入力の拒否を確かめる" },
  "処理": [
    "二値エントロピーが 0.5 で1、0 と 1 で0になることを確かめる",
    "命題の状態・反例・reopen 回数が要約に反映されることを確かめる",
    "較正誤差が完全に一致する予測で0、区間ごとのずれで期待値になることを確かめる",
    "区間数0、範囲外・非有限の予測確率を拒否する"
  ]
}
*/
void test_belief_metrics() {
    require(std::abs(binary_entropy_bits(0.5) - 1.0) < 1e-12, "entropy at 0.5 must be 1 bit");
    require(binary_entropy_bits(0.0) == 0.0 && binary_entropy_bits(1.0) == 0.0, "entropy at 0 and 1 must be 0");

    RuleBeliefGraph graph(BeliefPolicy{2, 0.6, 2});
    graph.add_hypothesis(RuleHypothesis{"H_a", "legality", {}, 0, 0, 0});
    graph.add_hypothesis(RuleHypothesis{"H_b", "legality", {}, 0, 0, 0});
    for (int i = 0; i < 3; ++i) {
        graph.record_support("H_a");
    }
    graph.record_contradiction("H_b");
    const BeliefSummary summary = summarize_beliefs(graph);
    require(summary.hypothesis_count == 2, "summary must count hypotheses");
    require(summary.confirmed_count == 1, "H_a must be counted as confirmed");
    require(summary.contested_count == 1, "H_b must be counted as contested");
    require(summary.uncertain_count == 0, "no hypothesis must be uncertain");
    require(summary.total_contradictions == 1 && summary.total_reopens == 0, "contradiction count mismatch");
    require(summary.mean_entropy_bits > 0.0 && summary.mean_entropy_bits <= 1.0, "mean entropy out of range");
    require(summarize_beliefs(RuleBeliefGraph{}).mean_entropy_bits == 0.0, "empty graph entropy must be 0");

    const std::vector<CalibrationSample> perfect{{1.0, true}, {0.0, false}};
    require(expected_calibration_error(perfect, 10) == 0.0, "perfect calibration must give 0");
    // 区間 [0.8, 0.9) に予測0.8の件数4、正例2。ずれは |0.8 - 0.5| = 0.3 で、全4件が対象。
    const std::vector<CalibrationSample> shifted{{0.8, true}, {0.8, false}, {0.8, true}, {0.8, false}};
    require(std::abs(expected_calibration_error(shifted, 10) - 0.3) < 1e-12, "calibration gap mismatch");
    require(expected_calibration_error({}, 10) == 0.0, "empty samples must give 0");

    expect_throw([] { expected_calibration_error({{1.0, true}}, 0); }, "zero bins must be rejected");
    expect_throw([] { binary_entropy_bits(1.5); }, "entropy input above 1 must be rejected");
    expect_throw([] { binary_entropy_bits(std::nan("")); }, "entropy input NaN must be rejected");
    expect_throw([] { expected_calibration_error({{1.2, true}}, 10); }, "predicted above 1 must be rejected");
}

/*
{
  "責務": { "main": "Rule Belief関連の検査を順に実行し、結果を終了コードで返す" },
  "処理": [
    "各検査を実行する",
    "例外が出た時は理由を表示して失敗にする",
    "全て通過したら成功を表示する"
  ],
  "戻り値": { "exit_code": "全検査が通過すれば0" }
}
*/
int main() {
    try {
        test_graph_status();
        test_counterexample_update();
        test_compiler();
        test_nearby_counterfactuals();
        test_siv();
        test_play_experiment();
        test_diversity();
        test_move_robustness();
        test_belief_metrics();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_rule_belief_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_rule_belief_test passed\n";
    return 0;
}
