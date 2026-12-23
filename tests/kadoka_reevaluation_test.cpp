#include "kadoka/confidence/confidence_scorer.hpp"
#include "kadoka/reevaluation/game_adapters.hpp"
#include "kadoka/reevaluation/reevaluation.hpp"
#include "kadoka/reevaluation/uncertainty.hpp"

#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::reevaluation;

/*
{
  "責務": "check: 条件がfalseならテストを失敗させる",
  "処理": ["1: 条件が偽なら例外で失敗理由を通知する"],
  "引数": ["condition: 検証条件", "message: 失敗理由"],
  "戻り値": "なし"
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "near: 2つの実数が許容差内で一致することを検証する",
  "処理": ["1: 差の絶対値が許容差以下か確認する"],
  "引数": ["actual: 実測値", "expected: 期待値", "tolerance: 許容差", "message: 失敗理由"],
  "戻り値": "なし"
}
*/
void near(const double actual, const double expected, const double tolerance, const char* message) {
    check(std::fabs(actual - expected) <= tolerance, message);
}

/*
{
  "責務": "expect_throw: 関数がstd::invalid_argumentを送出することを検証する",
  "処理": ["1: 関数を実行し、invalid_argumentが出ることを確認する"],
  "引数": ["action: 検証する処理", "message: 失敗理由"],
  "戻り値": "なし"
}
*/
void expect_throw(const std::function<void()>& action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": "test_uncertainty_formulas: 不確実性の式の golden 値と境界・不正入力の拒否を検証する",
  "処理": [
    "1: エントロピーの一様・確定・一般の値を確認する",
    "2: 不一致度の全一致・全相違・一部一致を確認する",
    "3: 評価値の散らばりと基準幅の飽和を確認する",
    "4: 差と RD の境界値を確認する",
    "5: 不正入力を拒否する"
  ],
  "引数": [],
  "戻り値": "なし"
}
*/
void test_uncertainty_formulas() {
    near(normalized_entropy({0.5, 0.5}), 1.0, 1e-12, "uniform entropy should be 1");
    near(normalized_entropy({1.0, 0.0}), 0.0, 1e-12, "deterministic entropy should be 0");
    near(normalized_entropy({0.25, 0.25, 0.25, 0.25}), 1.0, 1e-12, "uniform four-way entropy should be 1");
    near(normalized_entropy({0.5, 0.25, 0.25}), 0.9464, 1e-4, "entropy golden value");

    near(action_disagreement({"a", "a", "b"}), 1.0 - 2.0 / 3.0, 1e-12, "majority disagreement");
    near(action_disagreement({"a"}), 0.0, 1e-12, "single evaluator has no disagreement");
    near(action_disagreement({"a", "b", "c", "d"}), 0.75, 1e-12, "all different disagreement");

    near(value_disagreement({1.0, 3.0}, 2.0), 1.0 / 3.0, 1e-12, "value spread golden value");
    near(value_disagreement({5.0, 5.0}, 2.0), 0.0, 1e-12, "equal values have no spread");

    near(margin_uncertainty(0.0, 100.0), 1.0, 1e-12, "zero margin is fully uncertain");
    near(margin_uncertainty(100.0, 100.0), 0.5, 1e-12, "margin equal to scale is 0.5");
    near(source_reliability_weight(0.0, 350.0), 1.0, 1e-12, "zero RD has full weight");
    near(source_reliability_weight(350.0, 350.0), 0.5, 1e-12, "RD equal to reference is 0.5");

    expect_throw([] { (void)normalized_entropy({}); }, "empty entropy should be rejected");
    expect_throw([] { (void)normalized_entropy({0.5}); }, "single choice entropy should be rejected");
    expect_throw([] { (void)normalized_entropy({0.6, 0.6}); }, "non-normalized probabilities should be rejected");
    expect_throw([] { (void)normalized_entropy({-0.1, 1.1}); }, "negative probability should be rejected");
    expect_throw([] { (void)normalized_entropy({std::numeric_limits<double>::quiet_NaN(), 1.0}); },
                 "NaN probability should be rejected");
    expect_throw([] { (void)action_disagreement({}); }, "empty actions should be rejected");
    expect_throw([] { (void)value_disagreement({1.0}, 0.0); }, "zero scale should be rejected");
    expect_throw([] { (void)margin_uncertainty(-1.0, 1.0); }, "negative gap should be rejected");
    expect_throw([] { (void)source_reliability_weight(1.0, 0.0); }, "zero reference RD should be rejected");
}

/*
{
  "責務": "make_request: 検証用の正しい依頼を作る",
  "処理": ["1: 必須項目と2件の評価者を設定した依頼を返す"],
  "引数": [],
  "戻り値": "ReevaluationRequest"
}
*/
ReevaluationRequest make_request() {
    ReevaluationRequest request;
    request.game = "shogi";
    request.dataset_id = "dataset-a";
    request.dataset_revision = "rev-1";
    request.sample_id = "sample-1";
    request.state_key = "sfen-x";
    request.observed_action = "7g7f";
    request.observed_value = 30.0;
    request.evaluator_ids = {"eval-a", "eval-b"};
    return request;
}

/*
{
  "責務": "completed_eval: 完了した評価結果を作る",
  "処理": ["1: 評価者ID・手・評価値を設定した完了結果を返す"],
  "引数": ["id: 評価者ID", "action: 最善手", "value: 評価値"],
  "戻り値": "ReevaluationEvaluation"
}
*/
ReevaluationEvaluation completed_eval(const std::string& id, const std::string& action, const double value) {
    ReevaluationEvaluation evaluation;
    evaluation.evaluator_id = id;
    evaluation.status = EvaluationStatus::completed;
    evaluation.action = action;
    evaluation.value = value;
    return evaluation;
}

/*
{
  "責務": "test_contract_and_agreement: 依頼・結果の契約と一致判定を検証する",
  "処理": [
    "1: 一致する2件を agreed と判定し、元の着手との一致を確認する",
    "2: 手が異なる場合を disagreed と判定する",
    "3: 評価値の差が許容差を超える場合を disagreed と判定する",
    "4: 完了が1件なら undetermined とする",
    "5: 契約違反の結果を拒否する"
  ],
  "引数": [],
  "戻り値": "なし"
}
*/
void test_contract_and_agreement() {
    const ReevaluationRequest request = make_request();
    validate_request(request);

    const ReevaluationResult same =
        make_result(request, {completed_eval("eval-a", "7g7f", 30.0), completed_eval("eval-b", "7g7f", 35.0)});
    check(same.sample_id == "sample-1" && same.observed_action == "7g7f", "result should keep source identity");
    const AgreementJudgement agreed = judge_agreement(same, 10.0);
    check(agreed.state == AgreementState::agreed, "matching results should agree");
    check(agreed.completed_count == 2, "completed count should be 2");
    check(agreed.matches_observed_action == std::optional<bool>(true), "matching observed action expected");

    const ReevaluationResult different_action =
        make_result(request, {completed_eval("eval-a", "7g7f", 30.0), completed_eval("eval-b", "2g2f", 30.0)});
    const AgreementJudgement action_mismatch = judge_agreement(different_action, 10.0);
    check(action_mismatch.state == AgreementState::disagreed, "different actions should disagree");
    near(action_mismatch.action_disagreement, 0.5, 1e-12, "two different actions disagree by 0.5");

    const ReevaluationResult wide_value =
        make_result(request, {completed_eval("eval-a", "7g7f", 0.0), completed_eval("eval-b", "7g7f", 50.0)});
    check(judge_agreement(wide_value, 10.0).state == AgreementState::disagreed, "wide values should disagree");
    check(judge_agreement(wide_value, 60.0).state == AgreementState::agreed, "tolerance should admit the range");

    ReevaluationEvaluation failed;
    failed.evaluator_id = "eval-b";
    failed.status = EvaluationStatus::failed;
    failed.error = "backend timeout";
    const ReevaluationResult one_completed = make_result(request, {completed_eval("eval-a", "7g7f", 30.0), failed});
    check(judge_agreement(one_completed, 10.0).state == AgreementState::undetermined,
          "one completed result should be undetermined");
    check(judge_agreement(one_completed, 10.0).matches_observed_action == std::optional<bool>(true),
          "observed action can still be compared with the one completed action");

    expect_throw([&] { (void)make_result(request, {completed_eval("eval-z", "7g7f", 1.0)}); },
                 "evaluation from an unrequested evaluator should be rejected");
    expect_throw(
        [&] {
            (void)make_result(request, {completed_eval("eval-a", "7g7f", 1.0), completed_eval("eval-a", "7g7f", 2.0)});
        },
        "duplicate evaluator should be rejected");
    ReevaluationEvaluation no_label;
    no_label.evaluator_id = "eval-a";
    no_label.status = EvaluationStatus::completed;
    expect_throw([&] { (void)make_result(request, {no_label}); },
                 "completed result without action or value should be rejected");
    ReevaluationEvaluation no_error;
    no_error.evaluator_id = "eval-a";
    no_error.status = EvaluationStatus::failed;
    expect_throw([&] { (void)make_result(request, {no_error}); }, "failed result without error should be rejected");
    expect_throw([&] { (void)judge_agreement(same, -1.0); }, "negative tolerance should be rejected");

    ReevaluationRequest single = request;
    single.evaluator_ids = {"eval-a"};
    expect_throw([&] { validate_request(single); }, "single evaluator should be rejected");
}

/*
{
  "責務": "test_priority: 重み付き優先度の式、出典重み、境界を検証する",
  "処理": [
    "1: 両項の重み付き平均を確認する",
    "2: 不一致が無い場合は不確実性だけで計算する",
    "3: 出典重みで減衰することを確認する",
    "4: 不正な重みと範囲外の根拠を拒否する"
  ],
  "引数": [],
  "戻り値": "なし"
}
*/
void test_priority() {
    const WeightedPriorityCalculator balanced(PriorityWeights{1.0, 1.0});
    near(balanced.priority({0.8, 0.4, std::nullopt}), 0.6, 1e-12, "weighted average golden value");
    near(balanced.priority({0.8, std::nullopt, std::nullopt}), 0.8, 1e-12,
         "missing disagreement should not dilute uncertainty");
    near(balanced.priority({0.8, 0.4, 0.5}), 0.3, 1e-12, "source weight should scale priority");

    const WeightedPriorityCalculator uncertainty_only(PriorityWeights{1.0, 0.0});
    near(uncertainty_only.priority({0.2, 0.9, std::nullopt}), 0.2, 1e-12, "zero weight removes disagreement");

    expect_throw([] { (void)WeightedPriorityCalculator(PriorityWeights{0.0, 0.0}); },
                 "all-zero weights should be rejected");
    expect_throw([] { (void)WeightedPriorityCalculator(PriorityWeights{-1.0, 1.0}); },
                 "negative weight should be rejected");
    expect_throw([&] { (void)balanced.priority({1.5, std::nullopt, std::nullopt}); },
                 "uncertainty above one should be rejected");
    expect_throw(
        [] { (void)WeightedPriorityCalculator(PriorityWeights{0.0, 1.0}).priority({0.5, std::nullopt, std::nullopt}); },
        "uncertainty with zero weight and no disagreement should be rejected");
}

/*
{
  "責務": "test_adapters: ゲーム別adapterが共通の根拠へ正しく写し、共通scorerで扱えることを検証する",
  "処理": [
    "1: 将棋の評価値差・方策エントロピー・エンジン不一致を確認する",
    "2: 将棋の次点が最善を上回る入力を拒否する",
    "3: テトリスの得点差の100 cp換算と推定値の散らばりを確認する",
    "4: 麻雀の期待点差・方策エントロピー・標本世界の不一致を確認する",
    "5: 変換結果を DefaultConfidenceScorer で集約できることを確認する"
  ],
  "引数": [],
  "戻り値": "なし"
}
*/
void test_adapters() {
    shogi::SearchObservation search;
    search.search_depth = 8;
    search.best_score_cp = 120;
    search.second_score_cp = 20;
    search.policy_probabilities = {0.5, 0.5};
    search.engine_best_moves = {"7g7f", "7g7f"};
    const kadoka::confidence::ConfidenceInputs shogi_inputs = shogi::to_confidence_inputs(search);
    near(*shogi_inputs.candidate_gap_cp, 100.0, 1e-12, "shogi gap should be in cp");
    near(*shogi_inputs.policy_entropy, 1.0, 1e-12, "shogi uniform policy should have entropy 1");
    near(*shogi_inputs.engine_disagreement, 0.0, 1e-12, "agreeing engines should have no disagreement");
    check(shogi_inputs.search_depth == std::optional<std::uint32_t>(8), "search depth should be copied");

    shogi::SearchObservation single_choice;
    single_choice.policy_probabilities = {1.0};
    single_choice.engine_best_moves = {"7g7f"};
    const kadoka::confidence::ConfidenceInputs single_inputs = shogi::to_confidence_inputs(single_choice);
    check(!single_inputs.policy_entropy && !single_inputs.engine_disagreement,
          "single choice and single engine should not be used as evidence");

    shogi::SearchObservation reversed;
    reversed.best_score_cp = 10;
    reversed.second_score_cp = 20;
    expect_throw([&] { (void)shogi::to_confidence_inputs(reversed); }, "second score above best should be rejected");

    tetris::PlacementObservation placement;
    placement.placement_scores = {10.0, 4.0, 3.0};
    placement.rollout_scores = {10.0, 14.0};
    placement.reference_points = 50.0;
    const kadoka::confidence::ConfidenceInputs tetris_inputs = tetris::to_confidence_inputs(placement);
    near(*tetris_inputs.candidate_gap_cp, 12.0, 1e-12, "tetris gap 6 points should be 12 cp with reference 50");
    near(*tetris_inputs.engine_disagreement, 2.0 / 52.0, 1e-12, "tetris rollout spread golden value");

    tetris::PlacementObservation no_rollout;
    no_rollout.placement_scores = {10.0};
    no_rollout.reference_points = 50.0;
    const kadoka::confidence::ConfidenceInputs sparse = tetris::to_confidence_inputs(no_rollout);
    check(!sparse.candidate_gap_cp && !sparse.engine_disagreement, "one candidate should not give a gap");
    expect_throw(
        [&] {
            tetris::PlacementObservation invalid = no_rollout;
            invalid.reference_points = 0.0;
            (void)tetris::to_confidence_inputs(invalid);
        },
        "zero reference points should be rejected");

    mahjong::DecisionObservation decision;
    decision.action_probabilities = {0.5, 0.25, 0.25};
    decision.expected_points = {1000.0, 800.0, 700.0};
    decision.reference_points = 100.0;
    decision.sampled_world_best_actions = {"5m", "5m", "6p"};
    const kadoka::confidence::ConfidenceInputs mahjong_inputs = mahjong::to_confidence_inputs(decision);
    near(*mahjong_inputs.policy_entropy, 0.9464, 1e-4, "mahjong policy entropy golden value");
    near(*mahjong_inputs.candidate_gap_cp, 200.0, 1e-12, "mahjong top-two gap should be 200 cp");
    near(*mahjong_inputs.engine_disagreement, 1.0 / 3.0, 1e-12, "mahjong world disagreement golden value");

    const kadoka::confidence::DefaultConfidenceScorer scorer;
    const kadoka::confidence::ConfidenceResult scored = scorer.score(shogi_inputs);
    check(scored.evidence_count == 4, "shogi adapter should provide four evidence items");
    check(scored.confidence >= 0.0 && scored.confidence <= 1.0, "scored confidence should be within [0, 1]");
    const kadoka::confidence::ConfidenceResult from_tetris = scorer.score(tetris_inputs);
    check(from_tetris.evidence_count == 2, "tetris adapter should provide two evidence items");
}

/*
{
  "責務": "main: 不確実性の式、再評価の契約と一致判定、優先度、ゲーム別adapterを検査する",
  "処理": [
    "1: 不確実性の式を検証する",
    "2: 再評価の契約と一致判定を検証する",
    "3: 優先度計算を検証する",
    "4: ゲーム別adapterを検証する"
  ],
  "引数": [],
  "戻り値": "成功なら0、失敗なら1"
}
*/
int main() {
    try {
        test_uncertainty_formulas();
        test_contract_and_agreement();
        test_priority();
        test_adapters();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_reevaluation_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_reevaluation_test passed\n";
    return 0;
}
