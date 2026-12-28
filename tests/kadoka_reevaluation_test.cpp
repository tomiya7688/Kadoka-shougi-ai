#include "kadoka/reevaluation/game_confidence_adapters.hpp"
#include "kadoka/reevaluation/reevaluation.hpp"
#include "kadoka/reevaluation/shogi_confidence_adapter.hpp"

#include <cmath>
#include <functional>
#include <iostream>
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
  "責務": "chess・othello・Tetris・Mahjongのadapterの変換と拒否条件を確かめる",
  "処理": [
    "1: 各adapterの平均値と根拠数を確かめる",
    "2: 証明済み・合法手1つなどの境界を確かめる",
    "3: 根拠なし・範囲外が拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_game_adapters() {
    using namespace kadoka::reevaluation;

    const ChessConfidenceAdapter chess;
    PerfectInformationInputs search;
    search.top_move_margin = 0.2;
    search.search = DepthEvidence{5, 10};
    search.engine_disagreement = 0.1;
    const ReevaluationEvidence chess_evidence = chess.adapt(search);
    require(std::abs(chess_evidence.confidence - 1.6 / 3.0) < 1e-12, "chess evidences must be averaged");
    require(chess_evidence.evidence_count == 3, "chess evidence count");
    search.proven = true;
    const ReevaluationEvidence proven = OthelloConfidenceAdapter{}.adapt(search);
    require(proven.confidence == 1.0 && proven.evidence_count == 1, "proven result must be certain");
    require(proven.engine_disagreement && *proven.engine_disagreement == 0.1, "disagreement must be kept");
    expect_invalid([&] { (void)chess.adapt(PerfectInformationInputs{}); }, "no chess evidence must be rejected");
    PerfectInformationInputs no_reference;
    no_reference.search = DepthEvidence{3, 0};
    expect_invalid([&] { (void)chess.adapt(no_reference); }, "zero reference depth must be rejected");

    const TetrisConfidenceAdapter tetris;
    TetrisConfidenceInputs scores;
    scores.rollout_scores = {100.0, 300.0};
    scores.placement_margin = 50.0;
    scores.score_scale = 200.0;
    const ReevaluationEvidence tetris_evidence = tetris.adapt(scores);
    require(std::abs(tetris_evidence.confidence - 0.375) < 1e-12, "tetris spread and margin must be averaged");
    require(tetris_evidence.evidence_count == 2, "tetris evidence count");
    auto no_scale = scores;
    no_scale.score_scale = 0.0;
    expect_invalid([&] { (void)tetris.adapt(no_scale); }, "zero score_scale must be rejected");
    auto one_sample = scores;
    one_sample.rollout_scores = {100.0};
    expect_invalid([&] { (void)tetris.adapt(one_sample); }, "single rollout must be rejected");
    auto nan_score = scores;
    nan_score.rollout_scores = {100.0, std::nan("")};
    expect_invalid([&] { (void)tetris.adapt(nan_score); }, "NaN score must be rejected");

    const MahjongConfidenceAdapter mahjong;
    MahjongConfidenceInputs hidden;
    hidden.action_probabilities = {0.5, 0.5};
    hidden.belief_stability = BeliefStability{3, 4};
    const ReevaluationEvidence mahjong_evidence = mahjong.adapt(hidden);
    require(std::abs(mahjong_evidence.confidence - 0.375) < 1e-12, "mahjong entropy and stability must be averaged");
    MahjongConfidenceInputs forced;
    forced.action_probabilities = {1.0};
    require(mahjong.adapt(forced).confidence == 1.0, "single legal action must be certain");
    auto bad_sum = hidden;
    bad_sum.action_probabilities = {0.5, 0.4};
    expect_invalid([&] { (void)mahjong.adapt(bad_sum); }, "probabilities not summing to 1 must be rejected");
    auto bad_stability = hidden;
    bad_stability.belief_stability = BeliefStability{5, 4};
    expect_invalid([&] { (void)mahjong.adapt(bad_stability); }, "agreeing above total must be rejected");
    expect_invalid([&] { (void)mahjong.adapt(MahjongConfidenceInputs{}); }, "no mahjong evidence must be rejected");
}

} /* namespace */

int main() {
    try {
        test_request_validation();
        test_weighted_priority();
        test_shogi_adapter();
        test_game_adapters();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_reevaluation_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_reevaluation_test passed\n";
    return 0;
}
