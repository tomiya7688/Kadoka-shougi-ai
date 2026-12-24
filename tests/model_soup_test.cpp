#include "kadoka/training/model_soup.hpp"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace training = kadoka::training;

/* 実行した検証の件数。成功した検査だけを数える。 */
int g_checks = 0;

/*
{
  "責務": {
    "check": "1件の検証結果を数え、失敗時は理由付きで例外にする"
  },
  "引数": {
    "condition": "成立を期待する条件",
    "label": "失敗時に表示する検証名"
  },
  "エラー": {
    "runtime_error": "条件が成立しない場合"
  },
  "副作用": {
    "g_checks": "成功した検証の件数を1増やす"
  }
}
*/
void check(bool condition, const std::string& label) {
    if (!condition) {
        throw std::runtime_error("check failed: " + label);
    }
    ++g_checks;
}

/*
{
  "責務": {
    "make_candidate": "テスト用の統合候補を作る"
  },
  "引数": {
    "id": "候補のID",
    "weights": "候補の重み",
    "hall_of_fame": "Hall of Fame個体なら真"
  },
  "戻り値": {
    "candidate": "設定の識別子をarchの値に揃えた候補"
  }
}
*/
training::SoupCandidate make_candidate(const std::string& id, std::vector<double> weights, bool hall_of_fame = false) {
    training::SoupCandidate candidate;
    candidate.id = id;
    candidate.config_hash = "arch-v1";
    candidate.provenance = "seed-" + id;
    candidate.hall_of_fame = hall_of_fame;
    candidate.weights = std::move(weights);
    return candidate;
}

/*
{
  "責務": {
    "expect_throw": "入力の不備で invalid_argument が投げられることを確認する"
  },
  "引数": {
    "candidates": "不正な統合候補",
    "label": "検証名"
  }
}
*/
void expect_invalid(const std::vector<training::SoupCandidate>& candidates, const std::string& label) {
    bool thrown = false;
    try {
        training::uniform_soup(candidates);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, label);
}

/*
{
  "責務": {
    "test_uniform_mean": "通常候補の算術平均とL2距離を確認する"
  },
  "処理": [
    "3件の通常候補を入力順を変えて与え、同じ平均になることを確認する",
    "統合元のIDがID順に並び、距離が統合後の重みとの差と一致することを確認する"
  ]
}
*/
void test_uniform_mean() {
    const std::vector<training::SoupCandidate> forward = {
        make_candidate("c", {3.0, 0.0}),
        make_candidate("a", {1.0, 2.0}),
        make_candidate("b", {2.0, 4.0}),
    };
    const std::vector<training::SoupCandidate> reversed = {forward[2], forward[1], forward[0]};

    const training::SoupResult first = training::uniform_soup(forward);
    const training::SoupResult second = training::uniform_soup(reversed);
    check(first.weights.size() == 2 && first.weights[0] == 2.0 && first.weights[1] == 2.0,
          "uniform mean must be the element-wise average");
    check(first.weights == second.weights, "uniform soup must not depend on input order");
    check(first.ingredient_ids == std::vector<std::string>({"a", "b", "c"}), "ingredient ids must be sorted by id");
    check(first.soup_score == std::nullopt && first.evaluation_count == 0,
          "uniform soup must not report a score or evaluation");
    check(first.distance_to_soup.size() == 3, "distance must be reported for each ingredient");
    check(std::abs(first.distance_to_soup[0] - 1.0) < 1e-12,
          "distance of a to the soup must be the L2 distance (1.0 here)");
}

/*
{
  "責務": {
    "test_hall_of_fame_preserved": "Hall of Fame個体が平均から除外され、別に残ることを確認する"
  },
  "処理": [
    "通常候補2件と、極端な値を持つHall of Fame個体1件を与える",
    "平均が通常候補だけで決まることと、Hall of Fameが結果へ残ることを確認する"
  ]
}
*/
void test_hall_of_fame_preserved() {
    const std::vector<training::SoupCandidate> candidates = {
        make_candidate("normal-1", {1.0}),
        make_candidate("normal-2", {3.0}),
        make_candidate("hof-best", {100.0}, true),
    };
    const training::SoupResult result = training::uniform_soup(candidates);
    check(result.weights.size() == 1 && result.weights[0] == 2.0, "hall of fame weights must not enter the average");
    check(result.ingredient_ids == std::vector<std::string>({"normal-1", "normal-2"}),
          "ingredients must exclude hall of fame candidates");
    check(result.preserved_hall_of_fame_ids == std::vector<std::string>({"hof-best"}),
          "hall of fame candidates must be preserved by id");
}

/*
{
  "責務": {
    "test_greedy_selection": "greedy_soupが評価の上がる候補だけを残すことを確認する"
  },
  "処理": [
    "目標値に近い重みを良い候補とし、評価は負の二乗誤差とする",
    "悪い候補を加えると評価が下がるため、統合から外れることを確認する",
    "最終評価値が最良の個別候補の評価値以上であることを確認する"
  ]
}
*/
void test_greedy_selection() {
    const std::vector<double> target = {1.0, 1.0};
    const auto evaluate = [&target](std::span<const double> weights) {
        double error = 0.0;
        for (std::size_t i = 0; i < weights.size(); ++i) {
            const double diff = weights[i] - target[i];
            error += diff * diff;
        }
        return -error;
    };
    const std::vector<training::SoupCandidate> candidates = {
        make_candidate("good-a", {1.2, 0.9}),
        make_candidate("good-b", {0.8, 1.1}),
        make_candidate("bad", {10.0, -8.0}),
    };
    const training::SoupResult result = training::greedy_soup(candidates, evaluate);
    check(result.ingredient_ids == std::vector<std::string>({"good-a", "good-b"}),
          "greedy soup must keep only candidates that improve the score");
    check(result.soup_score.has_value(), "greedy soup must report the final score");
    check(*result.soup_score >= evaluate(std::vector<double>{1.2, 0.9}),
          "final score must not be worse than the best single candidate");
    check(result.evaluation_count == 5, "greedy soup must count each evaluation");
}

/*
{
  "責務": {
    "test_greedy_tie_not_added": "同点の候補は統合集合に加えないことを確認する"
  }
}
*/
void test_greedy_tie_not_added() {
    const auto evaluate = [](std::span<const double> weights) { return weights[0] > 0.0 ? 1.0 : 0.0; };
    const std::vector<training::SoupCandidate> candidates = {
        make_candidate("a", {1.0}),
        make_candidate("b", {2.0}),
        make_candidate("c", {-5.0}),
    };
    const training::SoupResult result = training::greedy_soup(candidates, evaluate);
    check(result.ingredient_ids == std::vector<std::string>({"a"}),
          "a candidate with an equal score must not be added");
    check(result.weights.size() == 1 && result.weights[0] == 1.0,
          "soup must equal the best single candidate when no addition improves");
}

/*
{
  "責務": {
    "test_diversity_loss_judgment": "多様性の低下量の計算、許容値との比較、不正な値の拒否を確認する"
  }
}
*/
void test_diversity_loss_judgment() {
    const training::DiversityLossVerdict kept = training::judge_diversity_loss(0.8, 0.7, 0.2);
    check(std::abs(kept.drop - 0.1) < 1e-12, "drop must be before minus after");
    check(kept.accepted, "a drop below the allowed value must be accepted");

    const training::DiversityLossVerdict at_limit = training::judge_diversity_loss(0.75, 0.5, 0.25);
    check(at_limit.accepted, "a drop equal to the allowed value must be accepted");

    const training::DiversityLossVerdict lost = training::judge_diversity_loss(0.8, 0.5, 0.2);
    check(!lost.accepted, "a drop above the allowed value must be rejected");

    const training::DiversityLossVerdict gained = training::judge_diversity_loss(0.5, 0.7, 0.0);
    check(gained.drop < 0.0 && gained.accepted, "an increase in diversity must be accepted");

    const double nan = std::numeric_limits<double>::quiet_NaN();
    bool rejected = false;
    try {
        training::judge_diversity_loss(nan, 0.5, 0.2);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "a non-finite entropy must be rejected with invalid_argument");

    rejected = false;
    try {
        training::judge_diversity_loss(0.5, 0.5, 1.5);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "an allowed drop outside [0, 1] must be rejected with invalid_argument");
}

/*
{
  "責務": {
    "test_rejections": "不正な入力を invalid_argument で拒否することを確認する"
  }
}
*/
void test_rejections() {
    expect_invalid({}, "empty candidates must be rejected");

    std::vector<training::SoupCandidate> empty_id = {make_candidate("", {1.0})};
    expect_invalid(empty_id, "empty id must be rejected");

    std::vector<training::SoupCandidate> duplicate = {make_candidate("x", {1.0}), make_candidate("x", {2.0})};
    expect_invalid(duplicate, "duplicate id must be rejected");

    std::vector<training::SoupCandidate> width = {make_candidate("x", {1.0}), make_candidate("y", {1.0, 2.0})};
    expect_invalid(width, "mismatched weight size must be rejected");

    std::vector<training::SoupCandidate> config = {make_candidate("x", {1.0}), make_candidate("y", {2.0})};
    config[1].config_hash = "arch-v2";
    expect_invalid(config, "mismatched config_hash must be rejected");

    std::vector<training::SoupCandidate> nan = {make_candidate("x", {std::numeric_limits<double>::quiet_NaN()})};
    expect_invalid(nan, "non-finite weights must be rejected");

    std::vector<training::SoupCandidate> only_hof = {make_candidate("h", {1.0}, true)};
    expect_invalid(only_hof, "hall of fame only input must be rejected");

    std::vector<training::SoupCandidate> no_hash = {make_candidate("x", {1.0})};
    no_hash[0].config_hash.clear();
    expect_invalid(no_hash, "empty config_hash must be rejected");

    bool nan_score_thrown = false;
    try {
        const std::vector<training::SoupCandidate> candidates = {make_candidate("x", {1.0})};
        training::greedy_soup(candidates,
                              [](std::span<const double>) { return std::numeric_limits<double>::quiet_NaN(); });
    } catch (const std::runtime_error&) {
        nan_score_thrown = true;
    }
    check(nan_score_thrown, "non-finite evaluation must be rejected");
}

} /* namespace */

int main() {
    try {
        test_uniform_mean();
        test_hall_of_fame_preserved();
        test_greedy_selection();
        test_greedy_tie_not_added();
        test_rejections();
        test_diversity_loss_judgment();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    std::printf("model_soup_test passed (%d checks)\n", g_checks);
    return 0;
}
