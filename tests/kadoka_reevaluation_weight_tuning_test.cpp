#include "kadoka/reevaluation/reevaluation.hpp"
#include "kadoka/reevaluation/weight_tuning.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::reevaluation::LeagueReevaluationObservation;
using kadoka::reevaluation::ReevaluationEvidence;
using kadoka::reevaluation::SampleKey;
using kadoka::reevaluation::tune_priority_weights;
using kadoka::reevaluation::WeightedReevaluationPriority;
using kadoka::reevaluation::WeightTuningConfig;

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
  "責務": "信頼度の補数と不一致から、整合する観測を作る",
  "処理": [
    "1: 信頼度を1からuncertaintyを引いた値にして、和が1になるようにする",
    "2: 不一致を提供済みとして設定する",
    "3: 対局数と負け数を設定する"
  ],
  "引数": {
    "uncertainty": "信頼度の補数（0から1）",
    "disagreement": "評価器間の不一致（0から1）",
    "games": "リーグ対局数",
    "losses": "負けた対局数"
  },
  "戻り値": "リーグ観測",
  "副作用": "なし",
  "エラー": "なし"
} */
LeagueReevaluationObservation make_observation(const double uncertainty, const double disagreement,
                                               const std::size_t games, const std::size_t losses) {
    LeagueReevaluationObservation observation;
    observation.key =
        SampleKey{"shogi", "dataset-a", "rev-1", "sample-" + std::to_string(games) + "-" + std::to_string(losses)};
    observation.evidence.uncertainty = uncertainty;
    observation.evidence.confidence = 1.0 - uncertainty;
    observation.evidence.engine_disagreement = disagreement;
    observation.evidence.evidence_count = 2;
    observation.league_games = games;
    observation.league_losses = losses;
    return observation;
}

/* {
  "責務": "重み調整の既定の設定を、小さな標本で試せるように作る",
  "処理": ["1: 観測数の下限だけを1に下げ、他は既定値のままにする"],
  "引数": {},
  "戻り値": "小標本用の設定",
  "副作用": "なし",
  "エラー": "なし"
} */
WeightTuningConfig small_sample_config() {
    WeightTuningConfig config;
    config.min_observations = 1;
    return config;
}

/* {
  "責務": "入力の契約違反（観測・設定）が拒否されることを確かめる",
  "処理": [
    "1: 対局数0・負け数が対局数を超える観測が拒否されることを確かめる",
    "2: 不正な根拠・識別子の観測が拒否されることを確かめる",
    "3: 観測数0・格子0・下限の範囲外の設定が拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_input_validation() {
    expect_invalid([] { (void)tune_priority_weights({make_observation(0.4, 0.2, 0, 0)}, small_sample_config()); },
                   "zero league games must be rejected");
    expect_invalid([] { (void)tune_priority_weights({make_observation(0.4, 0.2, 5, 6)}, small_sample_config()); },
                   "losses above games must be rejected");

    LeagueReevaluationObservation bad_key = make_observation(0.4, 0.2, 5, 1);
    bad_key.key.sample_id.clear();
    expect_invalid([&] { (void)tune_priority_weights({bad_key}, small_sample_config()); },
                   "empty sample_id must be rejected");

    LeagueReevaluationObservation bad_evidence = make_observation(0.4, 0.2, 5, 1);
    bad_evidence.evidence.confidence = 0.9;
    expect_invalid([&] { (void)tune_priority_weights({bad_evidence}, small_sample_config()); },
                   "inconsistent confidence and uncertainty must be rejected");

    WeightTuningConfig zero_observations;
    zero_observations.min_observations = 0;
    expect_invalid([&] { (void)tune_priority_weights({make_observation(0.4, 0.2, 5, 1)}, zero_observations); },
                   "zero min_observations must be rejected");

    WeightTuningConfig zero_grid;
    zero_grid.min_observations = 1;
    zero_grid.grid_steps = 0;
    expect_invalid([&] { (void)tune_priority_weights({make_observation(0.4, 0.2, 5, 1)}, zero_grid); },
                   "zero grid_steps must be rejected");

    WeightTuningConfig half_floor = small_sample_config();
    half_floor.min_weight = 0.5;
    expect_invalid([&] { (void)tune_priority_weights({make_observation(0.4, 0.2, 5, 1)}, half_floor); },
                   "min_weight of 0.5 or more must be rejected");

    WeightTuningConfig nan_floor = small_sample_config();
    nan_floor.min_weight = std::numeric_limits<double>::quiet_NaN();
    expect_invalid([&] { (void)tune_priority_weights({make_observation(0.4, 0.2, 5, 1)}, nan_floor); },
                   "NaN min_weight must be rejected");
}

/* {
  "責務": "観測数が不足する時は既定の重みを保ち、調整しないことを確かめる",
  "処理": [
    "1: 観測数が既定の下限30未満で、重みが0.5・0.5のままadjustedがfalseになることを確かめる",
    "2: 観測が空でも既定の重みが返ることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_insufficient_observations() {
    const std::vector<LeagueReevaluationObservation> few = {
        make_observation(0.8, 0.0, 10, 8),
        make_observation(0.2, 0.0, 10, 2),
    };
    const auto result = tune_priority_weights(few);
    require(!result.adjusted, "fewer observations than min_observations must not adjust");
    require(std::abs(result.uncertainty_weight - 0.5) < 1e-12, "default uncertainty weight must be kept");
    require(std::abs(result.disagreement_weight - 0.5) < 1e-12, "default disagreement weight must be kept");
    require(result.used_observations == 0, "no observations may be reported as used when not adjusting");

    const auto empty = tune_priority_weights({});
    require(!empty.adjusted, "empty input must not adjust");
    require(std::abs(empty.uncertainty_weight - 0.5) < 1e-12, "empty input must keep the default weight");
}

/* {
  "責務": "不確実性が誤り率を説明する時に、信頼度の補数の重みが上限側へ寄ることを確かめる",
  "処理": [
    "1: 不一致を0とし、誤り率を信頼度の補数と等しくした観測を与える",
    "2: 下限0.1・格子20の探索で、信頼度の補数の重みが0.9へ寄ることを確かめる",
    "3: 調整後の誤差が既定より小さいことを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_uncertainty_signal_is_preferred() {
    std::vector<LeagueReevaluationObservation> observations;
    for (const std::size_t losses : {2U, 4U, 6U, 8U})
        observations.push_back(make_observation(static_cast<double>(losses) / 10.0, 0.0, 10, losses));

    WeightTuningConfig config = small_sample_config();
    config.min_weight = 0.1;
    config.grid_steps = 20;
    const auto result = tune_priority_weights(observations, config);
    require(result.adjusted, "an informative uncertainty signal must adjust the weights");
    require(std::abs(result.uncertainty_weight - 0.9) < 1e-9, "uncertainty weight must move to the grid's upper bound");
    require(std::abs(result.disagreement_weight - 0.1) < 1e-9, "disagreement weight must be the complement");
    require(result.loss_after < result.loss_before, "adjusted weights must lower the weighted squared error");
    require(result.used_observations == observations.size(), "all observations must be counted as used");
}

/* {
  "責務": "不一致が誤り率を説明する時に、不一致の重みが上限側へ寄ることを確かめる",
  "処理": [
    "1: 不確実性を0とし、誤り率を不一致と等しくした観測を与える",
    "2: 下限0.1の探索で、信頼度の補数の重みが下限0.1へ寄ることを確かめる",
    "3: 重みの和が1であることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_disagreement_signal_is_preferred() {
    std::vector<LeagueReevaluationObservation> observations;
    for (const std::size_t losses : {1U, 3U, 5U, 7U, 9U})
        observations.push_back(make_observation(0.0, static_cast<double>(losses) / 10.0, 10, losses));

    WeightTuningConfig config = small_sample_config();
    config.min_weight = 0.1;
    const auto result = tune_priority_weights(observations, config);
    require(result.adjusted, "an informative disagreement signal must adjust the weights");
    require(std::abs(result.uncertainty_weight - 0.1) < 1e-9, "uncertainty weight must move to the lower bound");
    require(std::abs(result.uncertainty_weight + result.disagreement_weight - 1.0) < 1e-12, "weights must sum to 1");
}

/* {
  "責務": "信号が無い時は既定の重みに留まり、同点で調整しないことを確かめる",
  "処理": [
    "1: 優先度が全観測で誤り率と一致する（0.5・0.5の時の値と等しい）観測を与える",
    "2: 全ての格子が同じ誤差になるため、既定の0.5が維持されadjustedがfalseになることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_tie_keeps_default() {
    const std::vector<LeagueReevaluationObservation> observations = {
        make_observation(0.5, 0.5, 4, 2),
        make_observation(0.5, 0.5, 8, 4),
    };
    const auto result = tune_priority_weights(observations, small_sample_config());
    require(!result.adjusted, "a tie must keep the default weights");
    require(std::abs(result.uncertainty_weight - 0.5) < 1e-12, "tie must keep the default uncertainty weight");
    require(std::abs(result.loss_after - result.loss_before) < 1e-12, "tie must keep the same loss");
}

/* {
  "責務": "調整結果が優先度計算器へそのまま使え、既定の重みと一致することを確かめる",
  "処理": [
    "1: 調整後の重みで優先度計算器を作り、重み付き平均と一致することを確かめる",
    "2: 不確実性を重く見る調整結果が、既定より高い優先度を返すことを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_result_feeds_priority() {
    std::vector<LeagueReevaluationObservation> observations;
    for (const std::size_t losses : {2U, 4U, 6U, 8U})
        observations.push_back(make_observation(static_cast<double>(losses) / 10.0, 0.0, 10, losses));
    WeightTuningConfig config = small_sample_config();
    config.min_weight = 0.1;
    const auto result = tune_priority_weights(observations, config);

    ReevaluationEvidence evidence;
    evidence.confidence = 0.6;
    evidence.uncertainty = 0.4;
    evidence.engine_disagreement = 0.2;
    evidence.evidence_count = 1;

    const WeightedReevaluationPriority tuned(result.uncertainty_weight, result.disagreement_weight);
    const double expected = (result.uncertainty_weight * 0.4 + result.disagreement_weight * 0.2);
    require(std::abs(tuned.priority(evidence) - expected) < 1e-12, "tuned priority must use the tuned weights");
    require(tuned.priority(evidence) > WeightedReevaluationPriority().priority(evidence),
            "tuned priority must be higher than the default when uncertainty is favored");
}

} /* namespace */

int main() {
    try {
        test_input_validation();
        test_insufficient_observations();
        test_uncertainty_signal_is_preferred();
        test_disagreement_signal_is_preferred();
        test_tie_keeps_default();
        test_result_feeds_priority();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_reevaluation_weight_tuning_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_reevaluation_weight_tuning_test passed\n";
    return 0;
}
