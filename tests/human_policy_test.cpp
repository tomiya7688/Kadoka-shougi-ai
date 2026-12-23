#include "kadoka/training/human_policy.hpp"

#include <cmath>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi::training;

namespace {

/* 境界値の既定（テスト用の値。実際の境界は棋譜取得後に決める） */
const std::vector<double> kBoundaries = {1000.0, 1500.0, 2000.0};

/*
{
  "責務": {
    "check": "条件がfalseならテストを失敗させる"
  },
  "処理": [
    "条件を確認する",
    "falseなら失敗理由を例外で通知する"
  ],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": {}
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "near": "2つの実数が許容誤差内で等しいかを判定する"
  },
  "処理": [
    "差の絶対値を求める",
    "許容誤差以下なら true を返す"
  ],
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "equal": "許容誤差内なら true"
  }
}
*/
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "expect_throw": "関数が指定した例外を投げることを確認する"
  },
  "処理": [
    "関数を実行する",
    "例外型が一致すれば成功、投げなければ失敗として通知する"
  ],
  "引数": {
    "fn": "実行する関数",
    "message": "失敗理由"
  },
  "戻り値": {}
}
*/
template <typename ExceptionType> void expect_throw(const std::function<void()>& fn, const char* message) {
    try {
        fn();
    } catch (const ExceptionType&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": {
    "test_boundaries": "境界値の検査と、レーティングの段階振り分けを確認する"
  },
  "処理": [
    "正しい境界値を受け入れる",
    "要素数・有限性・昇順の違反を拒否する",
    "境界より小さい値は下の段階、等しい値は上の段階へ入ることを確認する",
    "有限でないレーティングは振り分けないことを確認する"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_boundaries() {
    validate_strength_boundaries(kBoundaries);
    expect_throw<std::invalid_argument>([] { validate_strength_boundaries({1000.0, 1500.0}); }, "too few boundaries");
    expect_throw<std::invalid_argument>([] { validate_strength_boundaries({1000.0, 1500.0, 1500.0}); },
                                        "equal boundaries must be rejected");
    expect_throw<std::invalid_argument>([] { validate_strength_boundaries({1000.0, 2000.0, 1500.0}); },
                                        "descending boundaries must be rejected");
    expect_throw<std::invalid_argument>([] { validate_strength_boundaries({1000.0, NAN, 2000.0}); },
                                        "NaN boundary must be rejected");

    check(assign_strength_level(999.9, kBoundaries) == std::optional<int>(1), "below first boundary is Lv1");
    check(assign_strength_level(1000.0, kBoundaries) == std::optional<int>(2), "equal boundary enters the upper level");
    check(assign_strength_level(1999.0, kBoundaries) == std::optional<int>(3), "Lv3 range");
    check(assign_strength_level(2000.0, kBoundaries) == std::optional<int>(4), "top boundary enters Lv4");
    check(!assign_strength_level(NAN, kBoundaries).has_value(), "NaN rating is not assigned");
    check(!assign_strength_level(INFINITY, kBoundaries).has_value(), "infinite rating is not assigned");
}

/*
{
  "責務": {
    "test_classify_game": "棋譜の採用判定が、AI・未検証・未取得・段階またぎを除外し、同段階の人間対局だけを採用することを確認する"
  },
  "処理": [
    "AI・bot の対局を除外する",
    "人間だと確認できていない対局を除外する",
    "レーティング未取得の対局を除外する",
    "段階をまたぐ対局を除外する",
    "同じ段階の人間対局を採用する"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_classify_game() {
    HumanGameRecord base{"hash-1", 1200.0, 1300.0, false, true};

    HumanGameRecord ai = base;
    ai.is_ai_or_bot = true;
    const GameClassification ai_result = classify_game(ai, kBoundaries);
    check(!ai_result.level.has_value() && ai_result.reason == "ai_or_bot", "AI game is excluded");

    HumanGameRecord unverified = base;
    unverified.human_verified = false;
    check(classify_game(unverified, kBoundaries).reason == "not_verified", "unverified game is excluded");

    HumanGameRecord unrated = base;
    unrated.rating_gote = std::nullopt;
    check(classify_game(unrated, kBoundaries).reason == "unrated", "unrated game is excluded");

    HumanGameRecord mixed = base;
    mixed.rating_gote = 1800.0;
    const GameClassification mixed_result = classify_game(mixed, kBoundaries);
    check(!mixed_result.level.has_value() && mixed_result.reason == "mixed_levels", "mixed-level game is excluded");

    const GameClassification included = classify_game(base, kBoundaries);
    check(included.level == std::optional<int>(2) && included.reason == "included", "same-level human game is Lv2");
}

/*
{
  "責務": {
    "test_numerics": "正規化・温度・交差エントロピー・順位付けの数値計算を確認する"
  },
  "処理": [
    "重みの正規化と不正な重みの拒否を確認する",
    "温度1で分布が変わらず、温度を下げると高い確率の手へ寄ることを確認する",
    "交差エントロピーの値と下限による有限化を確認する",
    "同点の順位が着手番号の昇順になることを確認する"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_numerics() {
    const std::vector<double> normalized = normalize_distribution({1.0, 3.0});
    check(near(normalized[0], 0.25) && near(normalized[1], 0.75), "normalize divides by the sum");
    expect_throw<std::invalid_argument>([] { normalize_distribution({0.0, 0.0}); }, "zero sum must be rejected");
    expect_throw<std::invalid_argument>([] { normalize_distribution({1.0, -1.0}); },
                                        "negative weight must be rejected");
    expect_throw<std::invalid_argument>([] { normalize_distribution({}); }, "empty weights must be rejected");

    const std::vector<double> base = {0.8, 0.2};
    const std::vector<double> same = apply_temperature(base, 1.0);
    check(near(same[0], 0.8) && near(same[1], 0.2), "temperature 1 keeps the distribution");
    const std::vector<double> sharper = apply_temperature(base, 0.5);
    /* 0.8^2 : 0.2^2 = 0.64 : 0.04 なので 0.64 / 0.68 */
    check(near(sharper[0], 0.64 / 0.68), "low temperature sharpens the distribution");
    expect_throw<std::invalid_argument>([&base] { apply_temperature(base, 0.0); }, "zero temperature must be rejected");

    check(near(cross_entropy_loss({0.5, 0.5}, 0), std::log(2.0)), "cross entropy of 0.5 is ln 2");
    const double floored = cross_entropy_loss({1.0, 0.0}, 1);
    check(std::isfinite(floored) && floored > 0.0, "zero probability gives a finite loss");
    expect_throw<std::out_of_range>([] { cross_entropy_loss({0.5, 0.5}, 2); }, "index out of range must be rejected");

    const std::vector<std::size_t> ranking = rank_moves({0.2, 0.4, 0.4});
    check(ranking == std::vector<std::size_t>({1, 2, 0}), "ties keep the smaller move index first");
}

/*
{
  "責務": {
    "test_selection": "的中判定・argmax・top-k sampling の選択を確認する"
  },
  "処理": [
    "top-k の的中を、順位の範囲で判定する",
    "argmax が最大確率の手を選ぶことを確認する",
    "top-k sampling が乱数に応じて上位 k 手から選ぶことを確認する",
    "不正な k と乱数を拒否する"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_selection() {
    const std::vector<double> probs = {0.5, 0.3, 0.2};
    check(top_k_contains(probs, 0, 1), "argmax move is top-1");
    check(!top_k_contains(probs, 2, 1), "third move is not top-1");
    check(top_k_contains(probs, 2, 3), "third move is in top-3");
    expect_throw<std::invalid_argument>([&probs] { top_k_contains(probs, 0, 0); }, "k=0 must be rejected");

    check(select_argmax(probs) == 0, "argmax selects the highest probability");

    /* 上位2手（0.5, 0.3）を 0.625 : 0.375 に正規化して選ぶ */
    check(select_top_k_sample(probs, 2, 0.0) == 0, "random 0 selects the top move");
    check(select_top_k_sample(probs, 2, 0.6) == 0, "random below 0.625 selects the top move");
    check(select_top_k_sample(probs, 2, 0.7) == 1, "random above 0.625 selects the second move");
    check(select_top_k_sample(probs, 2, 0.99) == 1, "sampling never picks outside top-k");
    expect_throw<std::invalid_argument>([&probs] { select_top_k_sample(probs, 2, 1.0); },
                                        "random 1.0 must be rejected");
    expect_throw<std::invalid_argument>([&probs] { select_top_k_sample(probs, 0, 0.5); }, "k=0 must be rejected");
}

/*
{
  "責務": {
    "test_metrics": "評価集計が件数・Top-k 的中・交差エントロピー平均を正しく数えることを確認する"
  },
  "処理": [
    "件数0の時の割合が0になることを確認する",
    "的中した局面と外した局面を加えて、Top-1 / Top-3 / Top-5 と平均損失を確認する"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_metrics() {
    PolicyMetrics metrics;
    check(near(top1_accuracy(metrics), 0.0) && near(mean_cross_entropy(metrics), 0.0), "empty metrics are zero");

    /* 1件目: 実際の手が1位。2件目: 実際の手が3位（Top-3 には入る） */
    add_policy_observation(metrics, {0.6, 0.3, 0.1}, 0);
    add_policy_observation(metrics, {0.5, 0.4, 0.1}, 1);
    add_policy_observation(metrics, {0.5, 0.4, 0.1}, 2);

    check(metrics.sample_count == 3, "sample count is 3");
    check(near(top1_accuracy(metrics), 1.0 / 3.0), "Top-1 accuracy counts only the first observation");
    check(near(top3_recall(metrics), 1.0), "Top-3 recall includes all three observations");
    check(near(top5_recall(metrics), 1.0), "Top-5 recall includes all three observations");
    const double expected = (-std::log(0.6) - std::log(0.4) - std::log(0.1)) / 3.0;
    check(near(mean_cross_entropy(metrics), expected), "mean cross entropy is the average of the losses");
}

} /* namespace */

/*
{
  "責務": {
    "main": "人間棋譜の Shougi man 向け数値・状態・検査の純粋部分のテストを実行する"
  },
  "処理": [
    "各テストを順に実行する",
    "失敗があれば理由を表示して終了コードを1にする"
  ],
  "引数": {},
  "戻り値": {
    "exit_code": "全て成功なら0、失敗があれば1"
  }
}
*/
int main() {
    try {
        test_boundaries();
        test_classify_game();
        test_numerics();
        test_selection();
        test_metrics();
    } catch (const std::exception& error) {
        std::cerr << "human_policy_test failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    std::cout << "human_policy_test passed\n";
    return EXIT_SUCCESS;
}
