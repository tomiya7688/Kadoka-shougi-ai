#include "kadoka/merry_slime/decision_confidence.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka;
using merry_slime::DecisionConfidenceInput;
using merry_slime::evaluate_decision_confidence;

// {
//   責務: [require: 条件が偽なら例外で失敗を報告する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   エラー: [条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [full_input: 全条件が揃い停止可能になる入力を作る],
//   戻り値: [input: 完了深さ6・gap 300cp・連続安定3・PV一致6手・変動0・失敗0・不安定要因なし],
//   副作用: [なし]
// }
DecisionConfidenceInput full_input() {
    DecisionConfidenceInput input;
    input.completed_depth = 6;
    input.min_depth = 4;
    input.best_second_gap_cp = 300.0;
    input.second_fully_completed = true;
    input.stable_depths = 3;
    input.pv_prefix_stable_plies = 6;
    input.score_volatility_cp = 0.0;
    input.aspiration_failures = 0;
    input.tactical_instability = false;
    return input;
}

// {
//   責務: [test_full_input_may_stop: 全条件が揃えば値1・停止可能になることを確かめる],
//   副作用: [なし],
//   エラー: [期待と異なる場合runtime_error]
// }
void test_full_input_may_stop() {
    const auto result = evaluate_decision_confidence(full_input());
    require(std::abs(result.value - 1.0) < 1e-9, "全条件満点の確度は1になる必要があります");
    require(result.may_stop, "全条件が揃えば停止可能になる必要があります");
    require(result.reason == "ok", "停止可能な理由は ok になる必要があります");
    require(result.version == "decision_confidence_v1", "算出版が一致する必要があります");
}

// {
//   責務: [test_min_depth_blocks_stop: 最低深さ未満では確度が高くても停止させないことを確かめる],
//   副作用: [なし],
//   エラー: [期待と異なる場合runtime_error]
// }
void test_min_depth_blocks_stop() {
    auto input = full_input();
    input.completed_depth = 3;
    const auto result = evaluate_decision_confidence(input);
    require(!result.may_stop, "最低深さ未満では停止させない必要があります");
    require(result.reason == "completed_depth が min_depth 未満", "理由が最低深さ未満を示す必要があります");
}

// {
//   責務: [test_second_incomplete_blocks_gap: 2位が未完了なら gap を使わず停止させないことを確かめる],
//   副作用: [なし],
//   エラー: [期待と異なる場合runtime_error]
// }
void test_second_incomplete_blocks_gap() {
    auto input = full_input();
    input.second_fully_completed = false;
    const auto result = evaluate_decision_confidence(input);
    require(!result.may_stop, "2位が未完了なら停止させない必要があります");
    require(std::abs(result.value - 0.65) < 1e-9, "2位未完了なら gap 項は0になる必要があります");
}

// {
//   責務: [test_tactical_blocks_stop: 不安定要因があれば停止させないことを確かめる],
//   副作用: [なし],
//   エラー: [期待と異なる場合runtime_error]
// }
void test_tactical_blocks_stop() {
    auto input = full_input();
    input.tactical_instability = true;
    const auto result = evaluate_decision_confidence(input);
    require(!result.may_stop, "不安定要因があれば停止させない必要があります");
    require(result.reason == "不安定要因がある", "理由が不安定要因を示す必要があります");
}

// {
//   責務: [test_single_stable_depth_blocks_stop: 単発の安定では停止させず連続判定を要求することを確かめる],
//   副作用: [なし],
//   エラー: [期待と異なる場合runtime_error]
// }
void test_single_stable_depth_blocks_stop() {
    auto input = full_input();
    input.stable_depths = 1;
    const auto result = evaluate_decision_confidence(input);
    require(!result.may_stop, "連続安定が2未満なら停止させない必要があります");
}

// {
//   責務: [test_aspiration_failures_reduce_value: fail-high/lowの回数が確度を下げ、上限付きで減点されることを確かめる],
//   副作用: [なし],
//   エラー: [期待と異なる場合runtime_error]
// }
void test_aspiration_failures_reduce_value() {
    auto input = full_input();
    input.aspiration_failures = 1;
    require(std::abs(evaluate_decision_confidence(input).value - 0.9) < 1e-9, "1回の失敗は10%減点する必要があります");
    input.aspiration_failures = 10;
    const auto result = evaluate_decision_confidence(input);
    require(std::abs(result.value - 0.7) < 1e-9, "失敗による減点は上限30%である必要があります");
    require(!result.may_stop, "確度が閾値未満なら停止させない必要があります");
}

// {
//   責務: [test_value_clamped_and_deterministic: 極端な入力でも値が0以上1以下になり、同じ入力で同じ結果になることを確かめる],
//   副作用: [なし],
//   エラー: [期待と異なる場合runtime_error]
// }
void test_value_clamped_and_deterministic() {
    auto input = full_input();
    input.best_second_gap_cp = 1e9;
    input.score_volatility_cp = 1e9;
    const auto first = evaluate_decision_confidence(input);
    const auto second = evaluate_decision_confidence(input);
    require(first.value >= 0.0 && first.value <= 1.0, "確度は0以上1以下である必要があります");
    require(first.value == second.value && first.may_stop == second.may_stop, "同じ入力で同じ結果になる必要があります");
}

// {
//   責務: [test_invalid_inputs_throw: 範囲外・非有限の入力を例外で拒否することを確かめる],
//   副作用: [なし],
//   エラー: [拒否されない場合runtime_error]
// }
void test_invalid_inputs_throw() {
    auto bad_min = full_input();
    bad_min.min_depth = 0;
    bool thrown = false;
    try {
        (void)evaluate_decision_confidence(bad_min);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "min_depth が0の入力は拒否する必要があります");

    auto nan_gap = full_input();
    nan_gap.best_second_gap_cp = std::numeric_limits<double>::quiet_NaN();
    thrown = false;
    try {
        (void)evaluate_decision_confidence(nan_gap);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "NaN の gap は拒否する必要があります");
}

} // namespace

int main() {
    try {
        test_full_input_may_stop();
        test_min_depth_blocks_stop();
        test_second_incomplete_blocks_gap();
        test_tactical_blocks_stop();
        test_single_stable_depth_blocks_stop();
        test_aspiration_failures_reduce_value();
        test_value_clamped_and_deterministic();
        test_invalid_inputs_throw();
    } catch (const std::exception& error) {
        std::cerr << "merry_slime_decision_confidence_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_decision_confidence_test passed\n";
    return 0;
}
