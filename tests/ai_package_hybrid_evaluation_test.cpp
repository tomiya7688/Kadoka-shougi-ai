#include "kadoka/ai_package/hybrid_evaluation.hpp"
#include "kadoka/confidence/confidence_scorer.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

using namespace kadoka::shogi::ai_package;

namespace {

int g_assertions = 0;
int g_failures = 0;

/*
{
  "責務": {
    "expect": "条件を1件の検証として数え、失敗を行番号つきで標準エラーへ出す"
  },
  "引数": {
    "condition": "検証する条件",
    "text": "条件の文字列",
    "line": "呼び出し行"
  },
  "副作用": {
    "標準エラー": "失敗時に診断行を書く"
  }
}
*/
void expect(bool condition, const char* text, int line) {
    ++g_assertions;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL line " << line << ": " << text << "\n";
    }
}

#define EXPECT(condition) expect((condition), #condition, __LINE__)

/*
{
  "責務": {
    "near": "2つの実数が許容誤差内で等しいかを判定する"
  },
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "equal": "許容誤差内ならtrue"
  }
}
*/
bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "expect_throws_invalid": "処理がstd::invalid_argumentを送出することを検証する"
  },
  "引数": {
    "action": "検証する処理",
    "line": "呼び出し行"
  },
  "副作用": {
    "標準エラー": "送出しなかった場合に診断行を書く"
  }
}
*/
template <typename Action> void expect_throws_invalid(Action action, int line) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "expected std::invalid_argument", line);
}

#define EXPECT_THROWS_INVALID(...) expect_throws_invalid([&] { static_cast<void>(__VA_ARGS__); }, __LINE__)

/*
{
  "責務": {
    "check_source_names": "評価の出どころの名前が安定していることを検証する"
  },
  "副作用": {
    "標準出力": "なし"
  }
}
*/
void check_source_names() {
    EXPECT(to_string(HybridEvaluationSource::None) == "none");
    EXPECT(to_string(HybridEvaluationSource::HandcraftedOnly) == "handcrafted_only");
    EXPECT(to_string(HybridEvaluationSource::LearnedOnly) == "learned_only");
    EXPECT(to_string(HybridEvaluationSource::Fused) == "fused");
}

/*
{
  "責務": {
    "check_fusion_both_present": "両成分があれば統合し、不一致量を求めることを検証する"
  },
  "処理": [
    "1: 手書き100cp・学習300cp・重み1:1で統合すると200cpになる",
    "2: 不一致量は200cpになる"
  ]
}
*/
void check_fusion_both_present() {
    const kadoka::score_fusion::WeightedFusion fusion;
    const HybridEvaluator evaluator(fusion, HybridEvaluatorConfig{100.0, 1.0, 1.0});
    const HybridEvaluation result = evaluator.evaluate(HybridEvaluationInput{100.0, 300.0, 1.0});
    EXPECT(result.source == HybridEvaluationSource::Fused);
    EXPECT(result.fused_cp && near(*result.fused_cp, 200.0));
    EXPECT(result.handcrafted_cp && near(*result.handcrafted_cp, 100.0));
    EXPECT(result.learned_cp && near(*result.learned_cp, 300.0));
    EXPECT(result.disagreement_cp && near(*result.disagreement_cp, 200.0));
}

/*
{
  "責務": {
    "check_fallback_when_learned_missing": "学習評価が欠損したら手書き評価だけで統合することを検証する"
  }
}
*/
void check_fallback_when_learned_missing() {
    const kadoka::score_fusion::WeightedFusion fusion;
    const HybridEvaluator evaluator(fusion, HybridEvaluatorConfig{100.0, 1.0, 1.0});
    const HybridEvaluation result = evaluator.evaluate(HybridEvaluationInput{-250.0, std::nullopt, 1.0});
    EXPECT(result.source == HybridEvaluationSource::HandcraftedOnly);
    EXPECT(result.fused_cp && near(*result.fused_cp, -250.0));
    EXPECT(!result.learned_cp);
    EXPECT(!result.disagreement_cp);
}

/*
{
  "責務": {
    "check_fallback_when_handcrafted_missing": "手書き評価が欠損したら学習評価だけで統合することを検証する"
  }
}
*/
void check_fallback_when_handcrafted_missing() {
    const kadoka::score_fusion::WeightedFusion fusion;
    const HybridEvaluator evaluator(fusion, HybridEvaluatorConfig{100.0, 1.0, 1.0});
    const HybridEvaluation result = evaluator.evaluate(HybridEvaluationInput{std::nullopt, 120.0, 1.0});
    EXPECT(result.source == HybridEvaluationSource::LearnedOnly);
    EXPECT(result.fused_cp && near(*result.fused_cp, 120.0));
    EXPECT(!result.handcrafted_cp);
    EXPECT(!result.disagreement_cp);
}

/*
{
  "責務": {
    "check_no_evidence_is_none": "両成分が欠損なら統合できず、出どころはNoneになることを検証する"
  }
}
*/
void check_no_evidence_is_none() {
    const kadoka::score_fusion::WeightedFusion fusion;
    const HybridEvaluator evaluator(fusion, HybridEvaluatorConfig{100.0, 1.0, 1.0});
    const HybridEvaluation result = evaluator.evaluate(HybridEvaluationInput{});
    EXPECT(result.source == HybridEvaluationSource::None);
    EXPECT(!result.fused_cp);
    EXPECT(!result.disagreement_cp);
}

/*
{
  "責務": {
    "check_zero_effective_weight": "学習評価の信頼度が0なら学習評価の影響が消え、手書き評価と同じ値になることを検証する"
  }
}
*/
void check_zero_effective_weight() {
    const kadoka::score_fusion::WeightedFusion fusion;
    const HybridEvaluator evaluator(fusion, HybridEvaluatorConfig{100.0, 1.0, 1.0});
    const HybridEvaluation result = evaluator.evaluate(HybridEvaluationInput{100.0, 900.0, 0.0});
    EXPECT(result.source == HybridEvaluationSource::Fused);
    EXPECT(result.fused_cp && near(*result.fused_cp, 100.0));
    EXPECT(result.disagreement_cp && near(*result.disagreement_cp, 800.0));
}

/*
{
  "責務": {
    "check_all_weights_zero_is_none": "有効重みの合計が0なら統合できず、Noneになることを検証する"
  }
}
*/
void check_all_weights_zero_is_none() {
    const kadoka::score_fusion::WeightedFusion fusion;
    const HybridEvaluator evaluator(fusion, HybridEvaluatorConfig{100.0, 0.0, 0.0});
    const HybridEvaluation result = evaluator.evaluate(HybridEvaluationInput{100.0, 300.0, 1.0});
    EXPECT(result.source == HybridEvaluationSource::None);
    EXPECT(!result.fused_cp);
}

/*
{
  "責務": {
    "check_invalid_inputs_rejected": "設定と成分の不正値が拒否されることを検証する"
  }
}
*/
void check_invalid_inputs_rejected() {
    const kadoka::score_fusion::WeightedFusion fusion;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    EXPECT_THROWS_INVALID(HybridEvaluator(fusion, HybridEvaluatorConfig{0.0, 1.0, 1.0}));
    EXPECT_THROWS_INVALID(HybridEvaluator(fusion, HybridEvaluatorConfig{nan, 1.0, 1.0}));
    EXPECT_THROWS_INVALID(HybridEvaluator(fusion, HybridEvaluatorConfig{100.0, -1.0, 1.0}));
    EXPECT_THROWS_INVALID(HybridEvaluator(fusion, HybridEvaluatorConfig{100.0, 1.0, inf}));

    const HybridEvaluator evaluator(fusion, HybridEvaluatorConfig{100.0, 1.0, 1.0});
    EXPECT_THROWS_INVALID(evaluator.evaluate(HybridEvaluationInput{nan, 1.0, 1.0}));
    EXPECT_THROWS_INVALID(evaluator.evaluate(HybridEvaluationInput{1.0, 1.0, 1.5}));
}

/*
{
  "責務": {
    "check_confidence_adapter_mapping": "観測が対応する入力欄へ写され、不一致量が0から1に収まることを検証する"
  }
}
*/
void check_confidence_adapter_mapping() {
    const ConfidenceAdapterConfig config{500.0};
    SearchIterationObservation observation;
    observation.depth = 6;
    observation.nodes = 12345;
    observation.time_ms = 800;
    observation.candidate_gap_cp = 50.0;
    observation.policy_entropy = 0.25;
    observation.disagreement_cp = 250.0;

    const kadoka::confidence::ConfidenceInputs inputs = to_confidence_inputs(observation, config);
    EXPECT(inputs.search_depth && *inputs.search_depth == 6U);
    EXPECT(inputs.search_nodes && *inputs.search_nodes == 12345U);
    EXPECT(inputs.search_time_ms && *inputs.search_time_ms == 800U);
    EXPECT(inputs.candidate_gap_cp && near(*inputs.candidate_gap_cp, 50.0));
    EXPECT(inputs.policy_entropy && near(*inputs.policy_entropy, 0.25));
    EXPECT(inputs.engine_disagreement && near(*inputs.engine_disagreement, 0.5));
    EXPECT(!inputs.source_rating);

    observation.disagreement_cp = 5000.0;
    const kadoka::confidence::ConfidenceInputs clamped = to_confidence_inputs(observation, config);
    EXPECT(clamped.engine_disagreement && near(*clamped.engine_disagreement, 1.0));

    observation.disagreement_cp = std::nullopt;
    const kadoka::confidence::ConfidenceInputs absent = to_confidence_inputs(observation, config);
    EXPECT(!absent.engine_disagreement);

    observation.disagreement_cp = -1.0;
    EXPECT_THROWS_INVALID(to_confidence_inputs(observation, config));
    observation.disagreement_cp = 1.0;
    EXPECT_THROWS_INVALID(to_confidence_inputs(observation, ConfidenceAdapterConfig{0.0}));
}

/*
{
  "責務": {
    "check_disagreement_lowers_confidence": "不一致が大きい局面ほど信頼度が下がり、候補差が小さい局面ほど下がることを検証する"
  },
  "補足": [
    "DefaultConfidenceScorerは不一致量を1から引いて根拠に使うため、向きを確かめる"
  ]
}
*/
void check_disagreement_lowers_confidence() {
    const kadoka::confidence::DefaultConfidenceScorer scorer;
    const ConfidenceAdapterConfig config{500.0};
    SearchIterationObservation agreed;
    agreed.depth = 6;
    agreed.nodes = 100000;
    agreed.time_ms = 1000;
    agreed.candidate_gap_cp = 200.0;
    agreed.disagreement_cp = 0.0;

    SearchIterationObservation disputed = agreed;
    disputed.disagreement_cp = 500.0;

    const kadoka::confidence::ConfidenceResult agreed_result = score_search_iteration(scorer, agreed, config);
    const kadoka::confidence::ConfidenceResult disputed_result = score_search_iteration(scorer, disputed, config);
    EXPECT(agreed_result.confidence > disputed_result.confidence);
    EXPECT(near(agreed_result.confidence + agreed_result.uncertainty, 1.0));
    EXPECT(disputed_result.evidence_count == agreed_result.evidence_count);

    SearchIterationObservation narrow = agreed;
    narrow.candidate_gap_cp = 0.0;
    const kadoka::confidence::ConfidenceResult narrow_result = score_search_iteration(scorer, narrow, config);
    EXPECT(agreed_result.confidence > narrow_result.confidence);
}

/*
{
  "責務": {
    "check_diagnostics_defaults": "診断値の既定がinf・Noneであることを検証する"
  }
}
*/
void check_diagnostics_defaults() {
    const AdaptiveSearchDiagnostics diagnostics;
    EXPECT(diagnostics.stop_mode == SearchStopMode::Full);
    EXPECT(diagnostics.stop_reason == AdaptiveStopReason::None);
    EXPECT(!diagnostics.fused_cp);
    EXPECT(!diagnostics.final_confidence);
}

} // namespace

/*
{
  "責務": {
    "main": "全検査を実行し、失敗件数で終了コードを決める"
  },
  "戻り値": {
    "exit_code": "失敗が無ければ0、あれば1"
  },
  "副作用": {
    "標準出力・標準エラー": "結果を書く"
  }
}
*/
int main() {
    check_source_names();
    check_fusion_both_present();
    check_fallback_when_learned_missing();
    check_fallback_when_handcrafted_missing();
    check_no_evidence_is_none();
    check_zero_effective_weight();
    check_all_weights_zero_is_none();
    check_invalid_inputs_rejected();
    check_confidence_adapter_mapping();
    check_disagreement_lowers_confidence();
    check_diagnostics_defaults();

    if (g_failures != 0) {
        std::cerr << "FAILED: " << g_failures << " of " << g_assertions << " checks\n";
        return 1;
    }
    std::cout << "PASS: " << g_assertions << " checks\n";
    return 0;
}
