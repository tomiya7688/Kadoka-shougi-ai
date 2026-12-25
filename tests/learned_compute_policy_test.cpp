#include "kadoka/learned_compute/compute_policy.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>

using kadoka::learned_compute::ComputeAction;
using kadoka::learned_compute::ComputeDecision;
using kadoka::learned_compute::ComputeFeatures;
using kadoka::learned_compute::ComputeWeights;
using kadoka::learned_compute::LearnedComputePolicy;

/*
{
  "責務": {
    "check": "条件がfalseならテストを失敗させる"
  },
  "処理": [
    "1: 条件が偽なら例外を投げる"
  ],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "runtime_error": "条件が偽"
  }
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "near": "2つの実数が許容誤差以内で一致するかを判定する"
  },
  "処理": [
    "1: 差の絶対値が許容誤差以下かを確かめる"
  ],
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "same": "一致すればtrue"
  },
  "副作用": {},
  "エラー": {}
}
*/
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "expect_invalid_argument": "処理が invalid_argument を投げることを検証する"
  },
  "処理": [
    "1: 処理を実行する",
    "2: invalid_argument が投げられれば成功とする"
  ],
  "引数": {
    "operation": "実行する処理",
    "message": "失敗理由"
  },
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "runtime_error": "例外が投げられなかった"
  }
}
*/
template <typename Operation> void expect_invalid_argument(Operation operation, const char* message) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": {
    "features_at": "テスト用の観測値を作る"
  },
  "処理": [
    "1: 引数の値を観測値の各項目へ入れる"
  ],
  "引数": {
    "value": "期待価値（centipawn）",
    "gap": "候補差（centipawn）",
    "time": "残り時間（ms）",
    "difficulty": "局面の難しさ"
  },
  "戻り値": {
    "features": "作った観測値"
  },
  "副作用": {},
  "エラー": {}
}
*/
ComputeFeatures features_at(const double value, const double gap, const double time, const double difficulty) {
    ComputeFeatures features;
    features.expected_search_value_cp = value;
    features.confidence_change = 0.0;
    features.candidate_gap_cp = gap;
    features.remaining_time_ms = time;
    features.position_difficulty = difficulty;
    return features;
}

/*
{
  "責務": {
    "test_names_and_defaults": "選択肢の文字列と、初期方策の既定値（一様・Stop）を検証する"
  },
  "処理": [
    "1: to_stringの文字列を確かめる",
    "2: 全0の重みでは確率が一様になり、同点でStopが選ばれることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "runtime_error": "検証に失敗"
  }
}
*/
void test_names_and_defaults() {
    check(to_string(ComputeAction::Stop) == "stop", "stop name");
    check(to_string(ComputeAction::Deepen) == "deepen", "deepen name");
    check(to_string(ComputeAction::BranchExpand) == "branch_expand", "branch_expand name");

    const LearnedComputePolicy policy;
    const ComputeDecision decision = policy.decide(features_at(50.0, 30.0, 500.0, 0.4));
    check(decision.action == ComputeAction::Stop, "tie must choose the first action");
    for (const double probability : decision.probabilities)
        check(near(probability, 1.0 / 3.0), "zero weights must give a uniform distribution");
}

/*
{
  "責務": {
    "test_normalization": "正規化の式と定数項を、既知の値で検証する"
  },
  "処理": [
    "1: 期待価値100cpと候補差100cpが0.5になることを確かめる",
    "2: 残り時間1000msが0.5になることを確かめる",
    "3: 確信度変化と難しさがそのまま入り、定数項が1になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "runtime_error": "検証に失敗"
  }
}
*/
void test_normalization() {
    ComputeFeatures features = features_at(100.0, 100.0, 1000.0, 0.25);
    features.confidence_change = -0.5;
    const auto input = kadoka::learned_compute::normalize_features(features);
    check(near(input[0], 0.5), "expected value must be halved at 100cp");
    check(near(input[1], -0.5), "confidence change must pass through");
    check(near(input[2], 0.5), "candidate gap must be halved at 100cp");
    check(near(input[3], 0.5), "remaining time must be halved at 1000ms");
    check(near(input[4], 0.25), "difficulty must pass through");
    check(near(input[5], 1.0), "bias must be 1");

    const auto zero = kadoka::learned_compute::normalize_features(features_at(0.0, 0.0, 0.0, 0.0));
    check(near(zero[0], 0.0) && near(zero[2], 0.0) && near(zero[3], 0.0), "zero inputs must map to zero");
}

/*
{
  "責務": {
    "test_invalid_features": "範囲外・非有限の観測値を拒否し、例外型を揃えることを検証する"
  },
  "処理": [
    "1: 負の期待価値、負の候補差、負の残り時間を拒否する",
    "2: 確信度変化が範囲外、難しさが範囲外を拒否する",
    "3: NaNと無限大を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "runtime_error": "検証に失敗"
  }
}
*/
void test_invalid_features() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    expect_invalid_argument([] { (void)kadoka::learned_compute::normalize_features(features_at(-1.0, 0.0, 0.0, 0.0)); },
                            "negative expected value must be rejected");
    expect_invalid_argument([] { (void)kadoka::learned_compute::normalize_features(features_at(0.0, -1.0, 0.0, 0.0)); },
                            "negative candidate gap must be rejected");
    expect_invalid_argument([] { (void)kadoka::learned_compute::normalize_features(features_at(0.0, 0.0, -1.0, 0.0)); },
                            "negative remaining time must be rejected");
    expect_invalid_argument([] { (void)kadoka::learned_compute::normalize_features(features_at(0.0, 0.0, 0.0, 1.5)); },
                            "difficulty above 1 must be rejected");
    expect_invalid_argument(
        [] {
            ComputeFeatures features;
            features.confidence_change = 1.5;
            (void)kadoka::learned_compute::normalize_features(features);
        },
        "confidence change above 1 must be rejected");
    expect_invalid_argument(
        [nan] { (void)kadoka::learned_compute::normalize_features(features_at(nan, 0.0, 0.0, 0.0)); },
        "NaN must be rejected");
    expect_invalid_argument(
        [inf] { (void)kadoka::learned_compute::normalize_features(features_at(0.0, inf, 0.0, 0.0)); },
        "infinity must be rejected");
}

/*
{
  "責務": {
    "test_learning_direction": "1回の更新で、選んだ選択肢の確率が上がり、その観測値での判定が変わることを検証する"
  },
  "処理": [
    "1: 全0の方策で観測値を1回学習させる（Deepen、報酬+1）",
    "2: 同じ観測値で判定し、Deepenの確率が上がっていることを確かめる",
    "3: 判定がDeepenになることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "runtime_error": "検証に失敗"
  }
}
*/
void test_learning_direction() {
    LearnedComputePolicy policy;
    const ComputeFeatures features = features_at(200.0, 150.0, 3000.0, 0.7);
    policy.learn(features, ComputeAction::Deepen, 1.0, 0.5);
    const ComputeDecision decision = policy.decide(features);
    check(decision.probabilities[1] > 1.0 / 3.0, "rewarded action probability must increase");
    check(decision.action == ComputeAction::Deepen, "rewarded action must be chosen after one update");
}

/*
{
  "責務": {
    "sample_action": "方策の確率に従って選択肢を1つ選ぶ（決定的な乱数列を使う）"
  },
  "処理": [
    "1: 乱数を [0, 1) の一様な値にする",
    "2: 確率の累積が初めて上回った選択肢を返す"
  ],
  "引数": {
    "decision": "方策の判定結果",
    "rng": "決定的な乱数生成器"
  },
  "戻り値": {
    "action": "確率に従って選んだ選択肢"
  },
  "副作用": {
    "rng": "乱数を1つ進める"
  },
  "エラー": {}
}
*/
ComputeAction sample_action(const ComputeDecision& decision, std::mt19937& rng) {
    const double u = static_cast<double>(rng()) / (static_cast<double>(rng.max()) + 1.0);
    double cumulative = 0.0;
    for (std::size_t action = 0; action < decision.probabilities.size(); ++action) {
        cumulative += decision.probabilities[action];
        if (u < cumulative)
            return static_cast<ComputeAction>(action);
    }
    return static_cast<ComputeAction>(decision.probabilities.size() - 1);
}

/*
{
  "責務": {
    "test_contextual_learning": "観測値ごとに報われる選択が違う経験を、選んだ行動だけの報酬で学習し、文脈ごとに選択が分かれることを検証する"
  },
  "処理": [
    "1: 易しい局面は停止が報われ、他は罰せられるとして、方策が選んだ行動だけに報酬を与えて学習する",
    "2: 難しい局面は枝の展開が報われ、他は罰せられるとして同様に学習する",
    "3: それぞれの局面で判定が期待どおりになることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "runtime_error": "検証に失敗"
  }
}
*/
void test_contextual_learning() {
    LearnedComputePolicy policy;
    const ComputeFeatures easy = features_at(0.0, 0.0, 100.0, 0.1);
    const ComputeFeatures hard = features_at(300.0, 200.0, 5000.0, 0.9);
    std::mt19937 rng(20261223U);
    for (int step = 0; step < 3000; ++step) {
        const ComputeAction easy_action = sample_action(policy.decide(easy), rng);
        policy.learn(easy, easy_action, easy_action == ComputeAction::Stop ? 1.0 : -1.0, 0.1);
        const ComputeAction hard_action = sample_action(policy.decide(hard), rng);
        policy.learn(hard, hard_action, hard_action == ComputeAction::BranchExpand ? 1.0 : -1.0, 0.1);
    }
    check(policy.decide(easy).action == ComputeAction::Stop, "easy position must stop");
    check(policy.decide(hard).action == ComputeAction::BranchExpand, "hard position must branch-expand");
}

/*
{
  "責務": {
    "test_learning_rejects_bad_input": "不正な報酬・学習率・選択肢を拒否し、失敗時に重みを変えないことを検証する"
  },
  "処理": [
    "1: 重みを記録する",
    "2: 不正な学習率・報酬・選択肢を与えて拒否されることを確かめる",
    "3: 拒否後も重みが記録と一致することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "runtime_error": "検証に失敗"
  }
}
*/
void test_learning_rejects_bad_input() {
    LearnedComputePolicy policy;
    const ComputeFeatures features = features_at(10.0, 10.0, 10.0, 0.5);
    const ComputeWeights before = policy.weights();
    const double nan = std::numeric_limits<double>::quiet_NaN();

    expect_invalid_argument([&] { policy.learn(features, ComputeAction::Stop, 1.0, 0.0); },
                            "zero rate must be rejected");
    expect_invalid_argument([&] { policy.learn(features, ComputeAction::Stop, 1.0, -0.1); },
                            "negative rate must be rejected");
    expect_invalid_argument([&] { policy.learn(features, ComputeAction::Stop, nan, 0.1); },
                            "NaN reward must be rejected");
    expect_invalid_argument([&] { policy.learn(features, static_cast<ComputeAction>(9), 1.0, 0.1); },
                            "unknown action must be rejected");

    for (std::size_t row = 0; row < before.rows.size(); ++row)
        for (std::size_t j = 0; j < before.rows[row].size(); ++j)
            check(policy.weights().rows[row][j] == before.rows[row][j], "rejected learning must not change weights");
}

/*
{
  "責務": {
    "test_invalid_weights": "非有限の重みで方策を作ることを拒否することを検証する"
  },
  "処理": [
    "1: NaNを含む重みで方策を作ろうとし、拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "runtime_error": "検証に失敗"
  }
}
*/
void test_invalid_weights() {
    ComputeWeights weights;
    weights.rows[2][3] = std::numeric_limits<double>::quiet_NaN();
    expect_invalid_argument(
        [&] {
            const LearnedComputePolicy policy(weights);
            (void)policy;
        },
        "NaN weight must be rejected");
}

/*
{
  "責務": {
    "main": "学習可能な停止・深読み・枝展開の方策の検証をまとめて実行する"
  },
  "処理": [
    "1: 名前・既定値・正規化・不正入力・学習の各検証を順に実行する",
    "2: 失敗があれば終了コードを1にする"
  ],
  "引数": {},
  "戻り値": {"exit_code": "全て成功なら0"},
  "副作用": {"標準出力": "成功時に結果を表示する"},
  "エラー": {"runtime_error": "いずれかの検証が失敗"}
}
*/
int main() {
    try {
        test_names_and_defaults();
        test_normalization();
        test_invalid_features();
        test_learning_direction();
        test_contextual_learning();
        test_learning_rejects_bad_input();
        test_invalid_weights();
    } catch (const std::exception& error) {
        std::cerr << "learned_compute_policy_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "learned_compute_policy_test passed\n";
    return 0;
}
