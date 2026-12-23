#include "kadoka/adaptive_search/adaptive_search.hpp"
#include "kadoka/confidence/confidence_scorer.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

namespace aas = kadoka::adaptive_search;
namespace conf = kadoka::confidence;
namespace fusion = kadoka::score_fusion;

/*
{
  "責務": "条件が偽なら失敗理由つきで例外を送出する（Releaseでも評価する）",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "期待する条件", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待する条件が偽ならruntime_error"
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "2つの浮動小数が許容誤差内で等しいかを確かめる",
  "処理": ["1: 差の絶対値を許容誤差と比べる"],
  "引数": {"actual": "実際の値", "expected": "期待値", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "許容誤差を超えればruntime_error"
}
*/
void require_near(const double actual, const double expected, const std::string& message) {
    require(std::abs(actual - expected) < 1e-9, message);
}

/*
{
  "責務": "完了した反復の観測を作る",
  "処理": ["1: 引数を観測の項目へ写す", "2: 候補差は200cpにする"],
  "引数": {
    "depth": "深さ",
    "nodes": "ノード数",
    "elapsed_ms": "経過時間（ミリ秒）",
    "move": "最善手",
    "score_cp": "評価値（cp）"
  },
  "戻り値": "作った観測",
  "副作用": "なし",
  "エラー": "なし"
}
*/
aas::IterationObservation make_observation(const std::uint32_t depth, const std::uint64_t nodes,
                                           const std::uint64_t elapsed_ms, const std::string& move,
                                           const double score_cp) {
    aas::IterationObservation observation;
    observation.depth = depth;
    observation.nodes = nodes;
    observation.elapsed_ms = elapsed_ms;
    observation.best_move = move;
    observation.score_cp = score_cp;
    observation.candidate_gap_cp = 200.0;
    return observation;
}

/*
{
  "責務": "処理が invalid_argument を送出することを確かめる",
  "処理": ["1: 処理を呼ぶ", "2: invalid_argumentなら成功とする"],
  "引数": {"action": "呼び出す処理", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "処理の副作用に従う",
  "エラー": "例外が送出されなければruntime_error"
}
*/
template <typename Action> void require_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": "学習評価が欠損なら手書き評価を返し、不一致度を出さないことを確かめる",
  "処理": ["1: 欠損のまま統合する", "2: 統合値・学習使用・不一致度を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void hybrid_fallback_without_learned() {
    const fusion::WeightedFusion weighted;
    const aas::HybridEvaluator evaluator(weighted, aas::HybridConfig{});
    const auto result = evaluator.evaluate(120.0, std::nullopt, 1.0);
    require_near(result.fused_cp, 120.0, "欠損時は手書き評価を返すこと");
    require(!result.learned_used, "欠損時は学習評価を使わないこと");
    require(!result.disagreement.has_value(), "欠損時は不一致度を出さないこと");
}

/*
{
  "責務": "学習の信頼度0では静的評価だけで決まり、不一致度は残すことを確かめる",
  "処理": ["1: 学習評価を信頼度0で統合する", "2: 手書き評価と一致し不一致度が残ることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void hybrid_zero_confidence_is_static() {
    const fusion::WeightedFusion weighted;
    const aas::HybridEvaluator evaluator(weighted, aas::HybridConfig{});
    const auto result = evaluator.evaluate(120.0, 500.0, 0.0);
    require_near(result.fused_cp, 120.0, "信頼度0の学習評価は統合に影響しないこと");
    require(!result.learned_used, "信頼度0なら学習評価を使ったと報告しないこと");
    require(result.disagreement.has_value(), "学習評価があれば不一致度を残すこと");
    require_near(*result.disagreement, 380.0 / 480.0, "不一致度は差/(差+尺度)であること");
}

/*
{
  "責務": "両方が有効なら既存ScoreFusionで加重平均することを確かめる",
  "処理": ["1: 等重みで統合する", "2: 信頼度を掛けた重みで統合する", "3: 不一致度を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void hybrid_fuses_both() {
    const fusion::WeightedFusion weighted;
    const aas::HybridEvaluator evaluator(weighted, aas::HybridConfig{});
    const auto equal = evaluator.evaluate(100.0, 200.0, 1.0);
    require_near(equal.fused_cp, 150.0, "等重みの加重平均になること");
    require(equal.learned_used, "両方有効なら学習評価を使うこと");
    require_near(*equal.disagreement, 0.5, "差100cpは尺度100cpで不一致度0.5になること");

    const auto weighted_by_confidence = evaluator.evaluate(100.0, 200.0, 0.5);
    require_near(weighted_by_confidence.fused_cp, 200.0 / 1.5, "信頼度を重みに掛けること");
}

/*
{
  "責務": "不正な入力と設定を拒否することを確かめる",
  "処理": ["1: 非有限の値を拒否する", "2: 範囲外の信頼度を拒否する", "3: 不正な尺度を拒否する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければruntime_error"
}
*/
void hybrid_rejects_invalid() {
    const fusion::WeightedFusion weighted;
    const aas::HybridEvaluator evaluator(weighted, aas::HybridConfig{});
    require_throws(
        [&] { static_cast<void>(evaluator.evaluate(std::numeric_limits<double>::quiet_NaN(), std::nullopt, 1.0)); },
        "NaNの手書き評価を拒否すること");
    require_throws([&] { static_cast<void>(evaluator.evaluate(1.0, 2.0, 1.5)); }, "信頼度1超を拒否すること");
    require_throws(
        [&] {
            const aas::HybridEvaluator bad(weighted, aas::HybridConfig{.disagreement_scale_cp = 0.0});
            static_cast<void>(bad);
        },
        "不一致度の尺度0を拒否すること");
}

/*
{
  "責務": "安定条件を連続で満たした時だけ収束と判定することを確かめる",
  "処理": ["1: 最初の反復は数えない", "2: 同じ条件が続くと安定数が増え、必要数で収束する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void convergence_needs_consecutive() {
    aas::ConvergenceDetector detector(aas::ConvergenceConfig{});
    require(!detector.observe(make_observation(1, 10, 1, "7g7f", 10.0), 0.95), "最初の反復では収束しないこと");
    require(detector.stable_count() == 0, "最初の反復は安定と数えないこと");
    require(!detector.observe(make_observation(2, 20, 2, "7g7f", 12.0), 0.95), "1回目の安定では収束しないこと");
    require(detector.stable_count() == 1, "安定数は1であること");
    require(!detector.observe(make_observation(3, 30, 3, "7g7f", 11.0), 0.95), "2回目の安定では収束しないこと");
    require(detector.observe(make_observation(4, 40, 4, "7g7f", 10.0), 0.95), "3回連続で収束すること");
}

/*
{
  "責務": "最善手の変化・変動超過・確信度不足で安定数が0に戻ることを確かめる",
  "処理": ["1: 最善手が変わると0に戻る", "2: 変動が上限を超えると0に戻る", "3: 確信度が下限未満で0に戻る"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void convergence_resets() {
    aas::ConvergenceDetector moved(aas::ConvergenceConfig{});
    moved.observe(make_observation(1, 1, 1, "7g7f", 10.0), 0.95);
    moved.observe(make_observation(2, 2, 2, "7g7f", 10.0), 0.95);
    require(moved.stable_count() == 1, "同じ手の反復で安定数が増えること");
    moved.observe(make_observation(3, 3, 3, "2g2f", 10.0), 0.95);
    require(moved.stable_count() == 0, "最善手が変わると安定数が0になること");

    aas::ConvergenceDetector jump(aas::ConvergenceConfig{});
    jump.observe(make_observation(1, 1, 1, "7g7f", 10.0), 0.95);
    jump.observe(make_observation(2, 2, 2, "7g7f", 10.0), 0.95);
    jump.observe(make_observation(3, 3, 3, "7g7f", 111.0), 0.95);
    require(jump.stable_count() == 0, "評価値の変動が100cpを超えると安定数が0になること");

    aas::ConvergenceDetector unsure(aas::ConvergenceConfig{});
    unsure.observe(make_observation(1, 1, 1, "7g7f", 10.0), 0.95);
    unsure.observe(make_observation(2, 2, 2, "7g7f", 10.0), 0.95);
    unsure.observe(make_observation(3, 3, 3, "7g7f", 10.0), 0.89);
    require(unsure.stable_count() == 0, "確信度が0.9未満だと安定数が0になること");
}

/*
{
  "責務": "収束設定と観測の不正値を拒否することを確かめる",
  "処理": ["1: 連続数0・負の変動上限・NaNの確信度下限を拒否する", "2: 空の最善手を拒否する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければruntime_error"
}
*/
void convergence_config_validation() {
    aas::ConvergenceConfig zero_stable;
    zero_stable.stable_iterations = 0;
    require_throws([&] { const aas::ConvergenceDetector detector(zero_stable); }, "連続反復数0を拒否すること");

    aas::ConvergenceConfig negative_delta;
    negative_delta.max_score_delta_cp = -1;
    require_throws([&] { const aas::ConvergenceDetector detector(negative_delta); }, "負の変動上限を拒否すること");

    aas::ConvergenceConfig nan_confidence;
    nan_confidence.min_confidence = std::numeric_limits<double>::quiet_NaN();
    require_throws([&] { const aas::ConvergenceDetector detector(nan_confidence); }, "NaNの確信度下限を拒否すること");

    aas::ConvergenceDetector detector(aas::ConvergenceConfig{});
    require_throws([&] { detector.observe(make_observation(1, 1, 1, "", 0.0), 0.95); }, "空の最善手を拒否すること");
}

/*
{
  "責務": "停止方針のモードごとの組み合わせ規則を検査することを確かめる",
  "処理": [
    "1: 既定はinfで有効であることを確かめる",
    "2: timeは正の時間上限と、上限未満の余裕を必要とする",
    "3: conは時間上限を持てない",
    "4: infは時間・深さ・ノード数の上限を持てない"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "規則が崩れればruntime_error"
}
*/
void policy_validation() {
    aas::AdaptiveSearchPolicy defaults;
    require(defaults.mode == aas::SearchStopMode::Full, "既定の停止モードはinfであること");
    aas::validate_policy(defaults);

    aas::AdaptiveSearchPolicy time_without_limit;
    time_without_limit.mode = aas::SearchStopMode::Time;
    require_throws([&] { aas::validate_policy(time_without_limit); }, "timeは時間上限が必要なこと");

    aas::AdaptiveSearchPolicy time_zero = time_without_limit;
    time_zero.time_limit_ms = 0;
    require_throws([&] { aas::validate_policy(time_zero); }, "時間上限0を拒否すること");

    aas::AdaptiveSearchPolicy time_margin = time_without_limit;
    time_margin.time_limit_ms = 100;
    time_margin.time_margin_ms = 100;
    require_throws([&] { aas::validate_policy(time_margin); }, "余裕が時間上限以上なら拒否すること");

    aas::AdaptiveSearchPolicy con_with_time;
    con_with_time.mode = aas::SearchStopMode::Convergence;
    con_with_time.time_limit_ms = 100;
    require_throws([&] { aas::validate_policy(con_with_time); }, "conは時間上限を持てないこと");

    aas::AdaptiveSearchPolicy full_with_time;
    full_with_time.time_limit_ms = 100;
    require_throws([&] { aas::validate_policy(full_with_time); }, "infは時間上限を持てないこと");

    aas::AdaptiveSearchPolicy full_with_depth;
    full_with_depth.depth_limit = 4;
    require_throws([&] { aas::validate_policy(full_with_depth); }, "infは深さの上限を持てないこと");

    aas::AdaptiveSearchPolicy full_with_nodes;
    full_with_nodes.node_limit = 1000;
    require_throws([&] { aas::validate_policy(full_with_nodes); }, "infはノード数の上限を持てないこと");
}

/*
{
  "責務": "infは収束・確信度・時間では止まらず、読み切りでだけ止まることを確かめる",
  "処理": [
    "1: 高確信度で安定した反復を多数流す",
    "2: 停止しないことを確かめる",
    "3: 読み切りで停止することを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void full_never_stops_by_convergence() {
    aas::AdaptiveStopController controller(aas::AdaptiveSearchPolicy{});
    for (std::uint32_t depth = 1; depth <= 50; ++depth) {
        const auto decision =
            controller.decide(make_observation(depth, 1000000ULL * depth, 100000ULL * depth, "7g7f", 10.0), 1.0, false);
        require(!decision.stop, "infは収束や確信度を満たしても停止しないこと");
    }
    require(controller.stable_count() > 3, "収束の状態は観測されていること");
    require(!controller.should_request_stop(std::numeric_limits<std::uint64_t>::max() / 2),
            "infは時間による停止要求を出さないこと");
    const auto exhausted = controller.decide(make_observation(51, 1, 1, "7g7f", 10.0), 1.0, true);
    require(exhausted.stop && exhausted.reason == aas::StopReason::Exhausted, "読み切りでは停止すること");
}

/*
{
  "責務": "conは連続安定の成立した反復でだけ停止することを確かめる",
  "処理": ["1: 低確信度の反復では停止しない", "2: 安定が必要数に達した反復で停止する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void convergence_stops_only_when_stable() {
    aas::AdaptiveSearchPolicy policy;
    policy.mode = aas::SearchStopMode::Convergence;
    aas::AdaptiveStopController controller(policy);
    for (std::uint32_t depth = 1; depth <= 3; ++depth) {
        const auto decision = controller.decide(make_observation(depth, depth, depth, "7g7f", 10.0), 0.5, false);
        require(!decision.stop, "確信度が下限未満なら停止しないこと");
    }
    require(!controller.decide(make_observation(4, 4, 4, "7g7f", 10.0), 0.95, false).stop,
            "確信度が満たされた最初の反復では停止しないこと");
    require(!controller.decide(make_observation(5, 5, 5, "7g7f", 10.0), 0.95, false).stop,
            "連続が足りない間は停止しないこと");
    const auto decision = controller.decide(make_observation(6, 6, 6, "7g7f", 10.0), 0.95, false);
    require(decision.stop && decision.reason == aas::StopReason::Converged, "3回連続の安定で停止すること");
}

/*
{
  "責務": "conの深さとノード数の上限で停止することを確かめる",
  "処理": ["1: 深さの上限に達すると停止する", "2: ノード数の上限に達すると停止する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void convergence_depth_and_node_limits() {
    aas::AdaptiveSearchPolicy by_depth;
    by_depth.mode = aas::SearchStopMode::Convergence;
    by_depth.depth_limit = 2;
    aas::AdaptiveStopController depth_controller(by_depth);
    require(!depth_controller.decide(make_observation(1, 1, 1, "7g7f", 10.0), 0.1, false).stop,
            "深さ上限に達する前は続行すること");
    const auto depth_stop = depth_controller.decide(make_observation(2, 2, 2, "2g2f", 20.0), 0.1, false);
    require(depth_stop.stop && depth_stop.reason == aas::StopReason::DepthLimit, "深さ上限で停止すること");

    aas::AdaptiveSearchPolicy by_nodes;
    by_nodes.mode = aas::SearchStopMode::Convergence;
    by_nodes.node_limit = 100;
    aas::AdaptiveStopController node_controller(by_nodes);
    const auto node_stop = node_controller.decide(make_observation(1, 100, 1, "7g7f", 10.0), 0.1, false);
    require(node_stop.stop && node_stop.reason == aas::StopReason::NodeLimit, "ノード数上限で停止すること");
}

/*
{
  "責務": "timeは収束すれば時間上限の前に早期終了し、上限では必ず停止することを確かめる",
  "処理": ["1: 収束で早期終了する", "2: 収束しなければ余裕を含めた時間上限で停止する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void time_early_convergence_and_limit() {
    aas::AdaptiveSearchPolicy policy;
    policy.mode = aas::SearchStopMode::Time;
    policy.time_limit_ms = 1000;
    policy.time_margin_ms = 50;

    aas::AdaptiveStopController early(policy);
    aas::StopDecision early_decision;
    for (std::uint32_t depth = 1; depth <= 4; ++depth)
        early_decision = early.decide(make_observation(depth, depth, 100ULL * depth, "7g7f", 10.0), 0.95, false);
    require(early_decision.stop && early_decision.reason == aas::StopReason::EarlyConvergence,
            "高確信度で安定すれば上限前に早期終了すること");

    aas::AdaptiveStopController limited(policy);
    require(!limited.should_request_stop(949), "余裕を含めて上限未満なら停止要求を出さないこと");
    require(limited.should_request_stop(950), "余裕を含めて上限に達すれば停止要求を出すこと");
    const auto before = limited.decide(make_observation(1, 1, 100, "7g7f", 10.0), 0.5, false);
    require(!before.stop, "上限前で低確信度なら続行すること");
    const auto at_limit = limited.decide(make_observation(2, 2, 950, "2g2f", 20.0), 0.5, false);
    require(at_limit.stop && at_limit.reason == aas::StopReason::TimeLimit, "上限で必ず停止すること");
}

/*
{
  "責務": "手書きと学習の不一致が大きいほど確信度が下がることを確かめる",
  "処理": ["1: 一致する統合結果と不一致の大きい統合結果を作る", "2: 既存ScoreFusionとConfidenceScorerで確信度を比べる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void confidence_lowers_with_disagreement() {
    const fusion::WeightedFusion weighted;
    const aas::HybridEvaluator evaluator(weighted, aas::HybridConfig{});
    const conf::DefaultConfidenceScorer scorer;
    const auto observation = make_observation(4, 100000, 500, "7g7f", 100.0);
    const auto agree = aas::score_iteration(scorer, observation, evaluator.evaluate(100.0, 100.0, 1.0));
    const auto disagree = aas::score_iteration(scorer, observation, evaluator.evaluate(100.0, -800.0, 1.0));
    require(disagree.confidence < agree.confidence, "不一致が大きい局面では確信度が下がること");
    require(agree.evidence_count >= 2, "探索と不一致の根拠を両方使うこと");
}

/*
{
  "責務": "候補差が小さい局面の確信度が低くなることを確かめる",
  "処理": ["1: 候補差だけ変えて確信度を比べる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void confidence_small_gap_is_low() {
    const fusion::WeightedFusion weighted;
    const aas::HybridEvaluator evaluator(weighted, aas::HybridConfig{});
    const conf::DefaultConfidenceScorer scorer;
    const auto hybrid = evaluator.evaluate(100.0, std::nullopt, 1.0);
    auto narrow = make_observation(4, 100000, 500, "7g7f", 100.0);
    narrow.candidate_gap_cp = 10.0;
    auto wide = narrow;
    wide.candidate_gap_cp = 500.0;
    require(aas::score_iteration(scorer, narrow, hybrid).confidence <
                aas::score_iteration(scorer, wide, hybrid).confidence,
            "候補差が小さいほど確信度が低いこと");
}

/*
{
  "責務": "名前と診断の値が実際の判定と一致することを確かめる",
  "処理": ["1: 名前を確かめる", "2: 診断に計測値と理由を写す"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void diagnostics_and_names() {
    require(std::string(aas::to_string(aas::SearchStopMode::Time)) == "time", "timeの名前");
    require(std::string(aas::to_string(aas::SearchStopMode::Convergence)) == "con", "conの名前");
    require(std::string(aas::to_string(aas::SearchStopMode::Full)) == "inf", "infの名前");
    require(std::string(aas::to_string(aas::StopReason::EarlyConvergence)) == "early_convergence", "理由の名前");

    const fusion::WeightedFusion weighted;
    const aas::HybridEvaluator evaluator(weighted, aas::HybridConfig{});
    const conf::DefaultConfidenceScorer scorer;
    const auto observation = make_observation(3, 300, 30, "7g7f", 100.0);
    const auto hybrid = evaluator.evaluate(100.0, 300.0, 1.0);
    const auto confidence = aas::score_iteration(scorer, observation, hybrid);
    const auto diagnostics = aas::make_diagnostics(aas::SearchStopMode::Convergence, aas::StopReason::Converged,
                                                   observation, hybrid, confidence, 3);
    require(diagnostics.stop_mode == aas::SearchStopMode::Convergence, "診断の停止モード");
    require(diagnostics.stop_reason == aas::StopReason::Converged, "診断の停止理由");
    require(diagnostics.completed_depth == 3 && diagnostics.nodes == 300 && diagnostics.elapsed_ms == 30,
            "診断の計測値");
    require(diagnostics.convergence_stable_count == 3, "診断の安定数");
    require_near(diagnostics.fused_cp, 200.0, "診断の統合評価");
    require(diagnostics.learned_cp.has_value() && diagnostics.disagreement.has_value(), "診断の学習評価と不一致度");
    require_near(diagnostics.final_confidence, confidence.confidence, "診断の確信度");
}

/*
{
  "責務": "同じ観測列と設定では同じ停止判定になることを確かめる",
  "処理": ["1: 同じ列を2つの制御器へ流す", "2: 停止判定と安定数が一致することを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が崩れればruntime_error"
}
*/
void deterministic_decisions() {
    aas::AdaptiveSearchPolicy policy;
    policy.mode = aas::SearchStopMode::Convergence;
    aas::AdaptiveStopController first(policy);
    aas::AdaptiveStopController second(policy);
    for (std::uint32_t depth = 1; depth <= 8; ++depth) {
        const std::string move = depth % 4 == 0 ? "2g2f" : "7g7f";
        const auto observation = make_observation(depth, depth, depth, move, 10.0);
        const auto a = first.decide(observation, 0.95, false);
        const auto b = second.decide(observation, 0.95, false);
        require(a.stop == b.stop && a.reason == b.reason, "同じ入力では同じ停止判定になること");
        require(first.stable_count() == second.stable_count(), "同じ入力では同じ安定数になること");
    }
}

}

/*
{
  "責務": "統合・収束・停止規則・確信度の接続・診断の検証を実行する",
  "処理": ["1: 各検証を順に実行する", "2: 失敗があれば理由を表示して終了コード1を返す"],
  "引数": {},
  "戻り値": "全て成功なら0",
  "副作用": "標準出力・標準エラーへ結果を書く",
  "エラー": "検証が失敗すれば1を返す"
}
*/
int main() {
    try {
        hybrid_fallback_without_learned();
        hybrid_zero_confidence_is_static();
        hybrid_fuses_both();
        hybrid_rejects_invalid();
        convergence_needs_consecutive();
        convergence_resets();
        convergence_config_validation();
        policy_validation();
        full_never_stops_by_convergence();
        convergence_stops_only_when_stable();
        convergence_depth_and_node_limits();
        time_early_convergence_and_limit();
        confidence_lowers_with_disagreement();
        confidence_small_gap_is_low();
        diagnostics_and_names();
        deterministic_decisions();
    } catch (const std::exception& error) {
        std::cerr << "adaptive_search_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "adaptive_search_test passed\n";
    return 0;
}
