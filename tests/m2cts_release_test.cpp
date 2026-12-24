#undef NDEBUG
#include "kadoka/m2cts/m2cts.hpp"
#include "kadoka/m2cts/m2cts_release.hpp"

#include <array>
#include <cassert>
#include <cmath>
#include <exception>
#include <span>
#include <string>

using namespace kadoka::shogi::m2cts;

namespace {

// {
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [make_set: 試験用の完全な checkpoint 組を作る],
//   引数: [version: bundle 版] [router: Router 版],
//   戻り値: [3専門家が揃った組]
// }
ChampionSet make_set(const std::string& version, const std::string& router) {
    ChampionSet set;
    set.bundle = make_default_bundle(version);
    set.router_version = router;
    return set;
}

// {
//   責務: [make_promoted: 昇格済みの判定を作る（試験用）],
//   戻り値: [promote が true の判定]
// }
PromotionDecision make_promoted() {
    PromotionDecision decision;
    decision.promote = true;
    decision.reason = PromotionReason::Promoted;
    return decision;
}

void test_wilson_lower_bound() {
    assert(wilson_lower_bound(0.0, 10.0) == 0.0);
    const double half = wilson_lower_bound(50.0, 100.0);
    assert(half > 0.39 && half < 0.5);
    // 同じ得点率でも試行数が多いほど下限は 0.5 に近づく
    assert(wilson_lower_bound(600.0, 1000.0) > wilson_lower_bound(60.0, 100.0));
    assert(wilson_lower_bound(1000.0, 1000.0) <= 1.0);
    expect_throws([] { (void)wilson_lower_bound(1.0, 0.0); });
    expect_throws([] { (void)wilson_lower_bound(11.0, 10.0); });
    expect_throws([] { (void)wilson_lower_bound(1.0, 10.0, 0.0); });
}

void test_dataset_recipe() {
    DatasetRecipe recipe;
    validate_dataset_recipe(recipe);
    const RecipeCounts counts = allocate_recipe_counts(recipe, 10);
    assert(counts.total == 10);
    assert(counts.self_play == 5 && counts.other_data == 3 && counts.general_retention == 2);

    // 件数の合計は必ず総数と一致する（端数の配分）
    DatasetRecipe thirds;
    thirds.self_play_ratio = 1.0 / 3.0;
    thirds.other_data_ratio = 1.0 / 3.0;
    thirds.general_retention_ratio = 1.0 / 3.0;
    const RecipeCounts split = allocate_recipe_counts(thirds, 100);
    assert(split.total == 100);
    assert(split.self_play == 34 && split.other_data == 33 && split.general_retention == 33);

    const RecipeCounts zero = allocate_recipe_counts(recipe, 0);
    assert(zero.total == 0);

    DatasetRecipe bad_sum = recipe;
    bad_sum.self_play_ratio = 0.9;
    expect_throws([&bad_sum] { validate_dataset_recipe(bad_sum); });
    DatasetRecipe negative = recipe;
    negative.other_data_ratio = -0.1;
    negative.self_play_ratio = 0.6;
    expect_throws([&negative] { validate_dataset_recipe(negative); });
    DatasetRecipe empty_version = recipe;
    empty_version.version.clear();
    expect_throws([&empty_version] { validate_dataset_recipe(empty_version); });
    expect_throws([&bad_sum] { (void)allocate_recipe_counts(bad_sum, 10); });
}

void test_promotion_decision() {
    PromotionOptions options;
    options.min_games = 100;

    const PromotionDecision few = decide_promotion(MatchTally{40, 0, 10}, options);
    assert(!few.promote && few.reason == PromotionReason::TooFewGames && few.games == 50);

    const PromotionDecision strong = decide_promotion(MatchTally{70, 10, 20}, options);
    assert(strong.promote && strong.reason == PromotionReason::Promoted);
    assert(std::abs(strong.score - 0.75) < 1e-12);
    assert(strong.lower_bound > 0.5);

    // 得点率が 0.5 を少し超える程度では統計的に昇格しない
    const PromotionDecision close = decide_promotion(MatchTally{52, 0, 48}, options);
    assert(!close.promote && close.reason == PromotionReason::NotSignificant);

    // 余裕を設定すると、同じ結果でも昇格しなくなる
    PromotionOptions strict = options;
    strict.margin = 0.3;
    assert(!decide_promotion(MatchTally{70, 10, 20}, strict).promote);

    const PromotionDecision empty = decide_promotion(MatchTally{}, options);
    assert(!empty.promote && empty.games == 0);
    PromotionOptions bad = options;
    bad.margin = 0.6;
    expect_throws([&bad] { (void)decide_promotion(MatchTally{70, 10, 20}, bad); });
}

void test_champion_slot() {
    ChampionSlot slot(make_set("bundle-v1", "router-v1"));
    assert(slot.current().bundle.version == "bundle-v1");
    assert(!slot.previous().has_value());

    // 判定が昇格でなければ現行は変わらない
    PromotionDecision rejected;
    expect_throws([&slot, &rejected] { slot.promote(make_set("bundle-v2", "router-v2"), rejected); });
    assert(slot.current().bundle.version == "bundle-v1");

    // 版が同じ候補は拒否し、状態を変えない
    expect_throws([&slot] { slot.promote(make_set("bundle-v1", "router-v9"), make_promoted()); });
    assert(slot.current().router_version == "router-v1");

    // 欠損した専門家を含む組は拒否する
    ChampionSet incomplete = make_set("bundle-v3", "router-v3");
    incomplete.bundle.experts[1].reset();
    expect_throws([&slot, &incomplete] { slot.promote(incomplete, make_promoted()); });
    assert(slot.current().bundle.version == "bundle-v1" && !slot.previous().has_value());

    slot.promote(make_set("bundle-v2", "router-v2"), make_promoted());
    assert(slot.current().bundle.version == "bundle-v2" && slot.current().router_version == "router-v2");
    assert(slot.previous().has_value() && slot.previous()->bundle.version == "bundle-v1");

    slot.rollback();
    assert(slot.current().bundle.version == "bundle-v1" && slot.current().router_version == "router-v1");
    assert(!slot.previous().has_value());
    expect_throws([&slot] { slot.rollback(); });

    expect_throws([] { (void)ChampionSlot(make_set("", "router-v1")); });
    expect_throws([] { (void)ChampionSlot(make_set("bundle-v1", "")); });
}

void test_expected_calibration_error() {
    const std::array<double, 4> perfect_p{0.0, 0.0, 1.0, 1.0};
    const std::array<bool, 4> perfect_y{false, false, true, true};
    assert(expected_calibration_error(perfect_p, perfect_y, 10) == 0.0);

    // 全件 0.9 で勝ちが半分だけなら、ECE は |0.5 - 0.9| = 0.4
    const std::array<double, 4> overconfident_p{0.9, 0.9, 0.9, 0.9};
    const std::array<bool, 4> overconfident_y{true, true, false, false};
    assert(std::abs(expected_calibration_error(overconfident_p, overconfident_y, 10) - 0.4) < 1e-12);

    // 1.0 は最後の区間に入り、範囲外にならない
    const std::array<double, 1> one_p{1.0};
    const std::array<bool, 1> one_y{true};
    assert(expected_calibration_error(one_p, one_y, 5) == 0.0);

    assert(expected_calibration_error(std::span<const double>{}, std::span<const bool>{}) == 0.0);
    expect_throws([] {
        const std::array<double, 1> p{0.5};
        (void)expected_calibration_error(p, std::span<const bool>{}, 10);
    });
    expect_throws([] {
        const std::array<double, 1> p{1.5};
        const std::array<bool, 1> y{true};
        (void)expected_calibration_error(p, y, 10);
    });
    expect_throws([] {
        const std::array<double, 1> p{0.5};
        const std::array<bool, 1> y{true};
        (void)expected_calibration_error(p, y, 0);
    });
}

} // namespace

int main() {
    test_wilson_lower_bound();
    test_dataset_recipe();
    test_promotion_decision();
    test_champion_slot();
    test_expected_calibration_error();
    return 0;
}
