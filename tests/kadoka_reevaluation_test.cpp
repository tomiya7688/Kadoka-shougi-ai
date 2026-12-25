#include "kadoka/reevaluation/generic_confidence_adapter.hpp"
#include "kadoka/reevaluation/reevaluation.hpp"
#include "kadoka/reevaluation/shogi_confidence_adapter.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::reevaluation::ReevaluationEvidence;
using kadoka::reevaluation::ReevaluationRequest;
using kadoka::reevaluation::SampleKey;
using kadoka::reevaluation::ShogiConfidenceAdapter;
using kadoka::reevaluation::WeightedReevaluationPriority;

/* {
  "責務": "条件が偽なら失敗を送出する",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "確かめる条件", "message": "失敗時の説明"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽ならstd::runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "関数がstd::invalid_argumentを送出することを確かめる",
  "処理": ["1: 関数を呼び、invalid_argumentなら成功とする"],
  "引数": {"fn": "検証する処理", "message": "失敗時の説明"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "送出されない場合はstd::runtime_error"
} */
void expect_invalid(const std::function<void()>& fn, const std::string& message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "検証に通る基準の依頼を作る",
  "処理": ["1: 既知の正しい識別子・根拠・評価器を設定する"],
  "引数": {},
  "戻り値": "有効な再評価依頼",
  "副作用": "なし",
  "エラー": "なし"
} */
ReevaluationRequest valid_request() {
    ReevaluationRequest request;
    request.key = SampleKey{"shogi", "dataset-a", "rev-1", "sample-1"};
    request.evidence.confidence = 0.6;
    request.evidence.uncertainty = 0.4;
    request.evidence.engine_disagreement = 0.2;
    request.evidence.evidence_count = 2;
    request.priority = 0.5;
    request.evaluator_ids = {"engine-a", "engine-b"};
    return request;
}

/* {
  "責務": "依頼の必須項目と範囲の検証を確かめる",
  "処理": [
    "1: 正しい依頼が通ることを確かめる",
    "2: 空項目・範囲外・非整合・重複などが拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_request_validation() {
    kadoka::reevaluation::validate_request(valid_request());

    auto empty_game = valid_request();
    empty_game.key.game.clear();
    expect_invalid([&] { kadoka::reevaluation::validate_request(empty_game); }, "empty game must be rejected");

    auto no_evaluator = valid_request();
    no_evaluator.evaluator_ids.clear();
    expect_invalid([&] { kadoka::reevaluation::validate_request(no_evaluator); }, "no evaluator must be rejected");

    auto duplicate = valid_request();
    duplicate.evaluator_ids = {"engine-a", "engine-a"};
    expect_invalid([&] { kadoka::reevaluation::validate_request(duplicate); }, "duplicate evaluator must be rejected");

    auto empty_evaluator = valid_request();
    empty_evaluator.evaluator_ids = {""};
    expect_invalid([&] { kadoka::reevaluation::validate_request(empty_evaluator); },
                   "empty evaluator id must be rejected");

    auto over_confident = valid_request();
    over_confident.evidence.confidence = 1.2;
    over_confident.evidence.uncertainty = -0.2;
    expect_invalid([&] { kadoka::reevaluation::validate_request(over_confident); },
                   "confidence outside [0, 1] must be rejected");

    auto mismatch = valid_request();
    mismatch.evidence.uncertainty = 0.5;
    expect_invalid([&] { kadoka::reevaluation::validate_request(mismatch); },
                   "confidence and uncertainty that do not sum to 1 must be rejected");

    auto nan_uncertainty = valid_request();
    nan_uncertainty.evidence.uncertainty = std::nan("");
    expect_invalid([&] { kadoka::reevaluation::validate_request(nan_uncertainty); },
                   "NaN uncertainty must be rejected");

    auto negative_disagreement = valid_request();
    negative_disagreement.evidence.engine_disagreement = -0.1;
    expect_invalid([&] { kadoka::reevaluation::validate_request(negative_disagreement); },
                   "negative disagreement must be rejected");

    auto no_evidence = valid_request();
    no_evidence.evidence.evidence_count = 0;
    expect_invalid([&] { kadoka::reevaluation::validate_request(no_evidence); },
                   "evidence_count of zero must be rejected");

    auto high_priority = valid_request();
    high_priority.priority = 1.5;
    expect_invalid([&] { kadoka::reevaluation::validate_request(high_priority); },
                   "priority outside [0, 1] must be rejected");
}

/* {
  "責務": "重み付き優先度の計算と重みの検証を確かめる",
  "処理": [
    "1: 既定の重みで不一致を含む平均が得られることを確かめる",
    "2: 不一致が未提供なら0として扱われることを確かめる",
    "3: 非有限・負・和0の重みが拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_weighted_priority() {
    ReevaluationEvidence evidence;
    evidence.confidence = 0.6;
    evidence.uncertainty = 0.4;
    evidence.engine_disagreement = 0.2;
    evidence.evidence_count = 2;

    const WeightedReevaluationPriority equal;
    require(std::abs(equal.priority(evidence) - 0.3) < 1e-12,
            "default weights must average uncertainty and disagreement");

    ReevaluationEvidence no_disagreement = evidence;
    no_disagreement.engine_disagreement = std::nullopt;
    require(std::abs(equal.priority(no_disagreement) - 0.2) < 1e-12, "missing disagreement must count as zero");

    const WeightedReevaluationPriority uncertainty_heavy(1.0, 3.0);
    require(std::abs(uncertainty_heavy.priority(evidence) - 0.25) < 1e-12, "custom weights must be applied");

    expect_invalid([] { (void)WeightedReevaluationPriority(-1.0, 1.0); }, "negative weight must be rejected");
    expect_invalid([] { (void)WeightedReevaluationPriority(std::nan(""), 1.0); }, "NaN weight must be rejected");
    expect_invalid([] { (void)WeightedReevaluationPriority(0.0, 0.0); }, "zero-sum weights must be rejected");
}

/* {
  "責務": "将棋の信頼度入力が共通の根拠へ正しく写ることを確かめる",
  "処理": [
    "1: source_uncertainty 350は0.5、depth 8は0.5、disagreement 0.25は1-0.25=0.75へ正規化されることを確かめる",
    "2: 3根拠の平均と補数、engine_disagreementの保持、根拠数3を確かめる",
    "3: 出典ratingだけの入力が拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_shogi_adapter() {
    const ShogiConfidenceAdapter adapter;

    kadoka::confidence::ConfidenceInputs inputs;
    inputs.source_uncertainty = 350.0;
    inputs.search_depth = 8;
    inputs.engine_disagreement = 0.25;
    const ReevaluationEvidence evidence = adapter.adapt(inputs);
    require(std::abs(evidence.confidence - 7.0 / 12.0) < 1e-12, "confidence must average the three evidences");
    require(std::abs(evidence.uncertainty - 5.0 / 12.0) < 1e-12, "uncertainty must be the complement");
    require(evidence.evidence_count == 3, "evidence_count must count the contributing evidences");
    require(evidence.engine_disagreement && *evidence.engine_disagreement == 0.25,
            "engine_disagreement must be kept as the normalized input");

    kadoka::confidence::ConfidenceInputs rating_only;
    rating_only.source_rating = 1500.0;
    expect_invalid([&] { (void)adapter.adapt(rating_only); }, "rating-only input must be rejected");
}

/* {
  "責務": "得点差のadapterが差の大きさで単調に信頼度を変え、無効な入力を拒否することを確かめる",
  "処理": [
    "1: 差0で信頼度0、差と尺度が等しければ0.5になることを確かめる",
    "2: 差が大きいほど信頼度が大きくなることを確かめる",
    "3: 不一致の有無で根拠数が変わり、無効な尺度・得点・不一致が拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_score_margin_adapter() {
    kadoka::reevaluation::ScoreMarginConfidenceAdapter adapter;
    kadoka::reevaluation::ScoreMarginConfidenceInputs inputs;
    inputs.best_score = 100.0;
    inputs.runner_up_score = 100.0;
    inputs.margin_scale = 50.0;

    const auto tie = adapter.adapt(inputs);
    require(std::abs(tie.confidence) < 1e-12, "zero margin must give zero confidence");
    require(std::abs(tie.uncertainty - 1.0) < 1e-12, "uncertainty must be the complement");
    require(tie.evidence_count == 1 && !tie.engine_disagreement, "no disagreement gives one evidence");

    inputs.runner_up_score = 50.0;
    require(std::abs(adapter.adapt(inputs).confidence - 0.5) < 1e-12, "margin equal to scale must give 0.5");

    // 次点が最良より大きくても差の絶対値を使う。
    inputs.best_score = 50.0;
    inputs.runner_up_score = 100.0;
    require(std::abs(adapter.adapt(inputs).confidence - 0.5) < 1e-12, "absolute margin must be used");

    inputs.best_score = 0.0;
    inputs.runner_up_score = -150.0;
    const double wide = adapter.adapt(inputs).confidence;
    require(wide > 0.5 && wide < 1.0, "larger margin must give larger confidence below 1");

    inputs.engine_disagreement = 0.25;
    const auto with_disagreement = adapter.adapt(inputs);
    require(with_disagreement.evidence_count == 2, "disagreement adds one evidence");
    require(with_disagreement.engine_disagreement && *with_disagreement.engine_disagreement == 0.25,
            "disagreement must be kept");

    auto bad_scale = inputs;
    bad_scale.margin_scale = 0.0;
    expect_invalid([&] { (void)adapter.adapt(bad_scale); }, "non-positive scale must be rejected");

    auto nan_score = inputs;
    nan_score.best_score = std::nan("");
    expect_invalid([&] { (void)adapter.adapt(nan_score); }, "NaN score must be rejected");

    auto bad_disagreement = inputs;
    bad_disagreement.engine_disagreement = 1.5;
    expect_invalid([&] { (void)adapter.adapt(bad_disagreement); }, "disagreement outside [0, 1] must be rejected");
}

/* {
  "責務": "確率分布のadapterがエントロピーから信頼度を求め、無効な分布を拒否することを確かめる",
  "処理": [
    "1: 一点集中で信頼度1、一様分布で信頼度0になることを確かめる",
    "2: 0の確率を含む分布が正しく扱われ、根拠数が要素数に依らないことを確かめる",
    "3: 要素不足・範囲外・和が1でない分布が拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_probability_adapter() {
    kadoka::reevaluation::ProbabilityConfidenceAdapter adapter;
    kadoka::reevaluation::ProbabilityConfidenceInputs inputs;

    inputs.outcome_probabilities = {1.0, 0.0, 0.0, 0.0};
    const auto certain = adapter.adapt(inputs);
    require(std::abs(certain.confidence - 1.0) < 1e-12, "point mass must give confidence 1");
    require(certain.evidence_count == 1, "distribution counts as one evidence");

    inputs.outcome_probabilities = {0.25, 0.25, 0.25, 0.25};
    require(std::abs(adapter.adapt(inputs).confidence) < 1e-12, "uniform distribution must give confidence 0");

    inputs.outcome_probabilities = {0.5, 0.5, 0.0};
    require(std::abs(adapter.adapt(inputs).confidence - (1.0 - std::log(2.0) / std::log(3.0))) < 1e-12,
            "zero probability must contribute nothing to entropy");

    inputs.outcome_probabilities = {0.7, 0.3};
    inputs.engine_disagreement = 0.1;
    const auto with_disagreement = adapter.adapt(inputs);
    require(with_disagreement.evidence_count == 2, "disagreement adds one evidence");

    inputs.outcome_probabilities = {1.0};
    expect_invalid([&] { (void)adapter.adapt(inputs); }, "a single outcome must be rejected");

    inputs.outcome_probabilities = {0.6, 0.6};
    expect_invalid([&] { (void)adapter.adapt(inputs); }, "distribution not summing to 1 must be rejected");

    inputs.outcome_probabilities = {1.2, -0.2};
    expect_invalid([&] { (void)adapter.adapt(inputs); }, "probability outside [0, 1] must be rejected");

    inputs.outcome_probabilities = {0.5, std::nan("")};
    expect_invalid([&] { (void)adapter.adapt(inputs); }, "NaN probability must be rejected");
}

/* {
  "責務": "各値の許容範囲の境界で、許容内は通り許容外は拒否されることを確かめる",
  "処理": [
    "1: 根拠の0と1、和の許容誤差1e-12の内外、不一致の1を確かめる",
    "2: 依頼の優先度0と1が通り、優先度の計算が0と1を返すことを確かめる",
    "3: 得点の無限大、確率の0と1、和の許容誤差1e-9の内外を確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_boundary_values() {
    ReevaluationEvidence edge;
    edge.confidence = 0.0;
    edge.uncertainty = 1.0;
    edge.engine_disagreement = 1.0;
    edge.evidence_count = 1;
    kadoka::reevaluation::validate_evidence(edge);

    edge.confidence = 1.0;
    edge.uncertainty = 0.0;
    kadoka::reevaluation::validate_evidence(edge);

    edge.confidence = 0.6;
    edge.uncertainty = 0.4 + 5e-13;
    kadoka::reevaluation::validate_evidence(edge);

    edge.uncertainty = 0.4 + 1e-11;
    expect_invalid([&] { kadoka::reevaluation::validate_evidence(edge); },
                   "sum beyond the 1e-12 tolerance must be rejected");

    edge.uncertainty = 0.4;
    edge.engine_disagreement = 1.0000001;
    expect_invalid([&] { kadoka::reevaluation::validate_evidence(edge); },
                   "disagreement just above 1 must be rejected");

    auto zero_priority = valid_request();
    zero_priority.priority = 0.0;
    kadoka::reevaluation::validate_request(zero_priority);

    auto one_priority = valid_request();
    one_priority.priority = 1.0;
    kadoka::reevaluation::validate_request(one_priority);

    ReevaluationEvidence full;
    full.confidence = 0.0;
    full.uncertainty = 1.0;
    full.engine_disagreement = 1.0;
    full.evidence_count = 1;
    const WeightedReevaluationPriority equal;
    require(std::abs(equal.priority(full) - 1.0) < 1e-12, "maximum evidence must give priority 1");

    ReevaluationEvidence none = full;
    none.uncertainty = 0.0;
    none.confidence = 1.0;
    none.engine_disagreement = 0.0;
    require(std::abs(equal.priority(none)) < 1e-12, "minimum evidence must give priority 0");

    kadoka::reevaluation::ScoreMarginConfidenceAdapter margin_adapter;
    kadoka::reevaluation::ScoreMarginConfidenceInputs infinite_score;
    infinite_score.best_score = std::numeric_limits<double>::infinity();
    infinite_score.runner_up_score = 0.0;
    expect_invalid([&] { (void)margin_adapter.adapt(infinite_score); }, "infinite score must be rejected");

    kadoka::reevaluation::ProbabilityConfidenceAdapter probability_adapter;
    kadoka::reevaluation::ProbabilityConfidenceInputs probabilities;
    probabilities.outcome_probabilities = {0.0, 1.0};
    require(std::abs(probability_adapter.adapt(probabilities).confidence - 1.0) < 1e-12,
            "a zero probability next to 1 must give confidence 1");

    probabilities.outcome_probabilities = {0.5, 0.5 + 5e-10};
    require(probability_adapter.adapt(probabilities).evidence_count == 1, "sum within 1e-9 must be accepted");

    probabilities.outcome_probabilities = {0.5, 0.5 + 1e-8};
    expect_invalid([&] { (void)probability_adapter.adapt(probabilities); },
                   "sum beyond the 1e-9 tolerance must be rejected");
}

} /* namespace */

int main() {
    try {
        test_request_validation();
        test_weighted_priority();
        test_shogi_adapter();
        test_score_margin_adapter();
        test_probability_adapter();
        test_boundary_values();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_reevaluation_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_reevaluation_test passed\n";
    return 0;
}
