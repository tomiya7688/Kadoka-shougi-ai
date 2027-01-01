#undef NDEBUG
#include "kadoka/m2cts/m2cts.hpp"
#include "kadoka/m2cts/m2cts_release.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <exception>
#include <set>
#include <span>
#include <string>
#include <vector>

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

// {
//   責務: [test_tally_by_domain: 専門領域別の対局集計と定義外の値の拒否を確かめる]
// }
void test_tally_by_domain() {
    const std::array<DomainGame, 5> games{
        DomainGame{PhaseDomain::Opening, MatchOutcome::Win},     DomainGame{PhaseDomain::Opening, MatchOutcome::Draw},
        DomainGame{PhaseDomain::Middlegame, MatchOutcome::Loss}, DomainGame{PhaseDomain::Endgame, MatchOutcome::Win},
        DomainGame{PhaseDomain::Endgame, MatchOutcome::Win},
    };
    const DomainTallies tallies = tally_by_domain(games);
    assert(tallies[0].wins == 1 && tallies[0].draws == 1 && tallies[0].losses == 0);
    assert(tallies[1].wins == 0 && tallies[1].draws == 0 && tallies[1].losses == 1);
    assert(tallies[2].wins == 2 && tallies[2].draws == 0 && tallies[2].losses == 0);

    // 対局が無い領域は全て 0。空の入力も受け付ける
    const DomainTallies empty = tally_by_domain(std::span<const DomainGame>{});
    for (const auto& tally : empty) {
        assert(tally.wins == 0 && tally.draws == 0 && tally.losses == 0);
    }

    // 定義外の専門領域・結果は拒否する
    expect_throws([] {
        const std::array<DomainGame, 1> bad{DomainGame{static_cast<PhaseDomain>(7), MatchOutcome::Win}};
        (void)tally_by_domain(bad);
    });
    expect_throws([] {
        const std::array<DomainGame, 1> bad{DomainGame{PhaseDomain::Opening, static_cast<MatchOutcome>(9)}};
        (void)tally_by_domain(bad);
    });
}

// {
//   責務: [test_promote_from_match: 対局結果から Champion 組への昇格を確かめる]
// }
void test_promote_from_match() {
    ChampionSlot slot(make_set("bundle-v1", "router-v1"));

    // 対局数が足りなければ保留し、候補を使わず現行を変えない
    const PromotionDecision pending = promote_from_match(slot, make_set("bundle-v2", "router-v2"), MatchTally{1, 0, 0});
    assert(!pending.promote && pending.reason == PromotionReason::TooFewGames);
    assert(slot.current().bundle.version == "bundle-v1" && !slot.previous().has_value());

    // 統計的に上回らなければ昇格しない（得点率 0.525、400 局）
    const PromotionDecision not_significant =
        promote_from_match(slot, make_set("bundle-v2", "router-v2"), MatchTally{210, 0, 190});
    assert(!not_significant.promote && not_significant.reason == PromotionReason::NotSignificant);
    assert(slot.current().bundle.version == "bundle-v1");

    // 不正な閾値は例外になり、状態を変えない
    PromotionOptions bad;
    bad.z = 0.0;
    expect_throws([&slot, &bad] {
        (void)promote_from_match(slot, make_set("bundle-v2", "router-v2"), MatchTally{300, 0, 100}, bad);
    });
    assert(slot.current().bundle.version == "bundle-v1");

    // 不完全な候補で Promoted になった時は拒否し、状態を変えない
    ChampionSet incomplete = make_set("bundle-v2", "router-v2");
    incomplete.bundle.experts[0].reset();
    expect_throws([&slot, &incomplete] { (void)promote_from_match(slot, incomplete, MatchTally{300, 0, 100}); });
    assert(slot.current().bundle.version == "bundle-v1" && !slot.previous().has_value());

    // 統計的に上回れば昇格し、1段階前の組を保持する
    const PromotionDecision promoted =
        promote_from_match(slot, make_set("bundle-v2", "router-v2"), MatchTally{300, 0, 100});
    assert(promoted.promote && promoted.reason == PromotionReason::Promoted);
    assert(slot.current().bundle.version == "bundle-v2" && slot.current().router_version == "router-v2");
    assert(slot.previous().has_value() && slot.previous()->bundle.version == "bundle-v1");

    // 版が現行と同じ候補は、判定が Promoted でも拒否する
    expect_throws(
        [&slot] { (void)promote_from_match(slot, make_set("bundle-v2", "router-v9"), MatchTally{300, 0, 100}); });
    assert(slot.current().router_version == "router-v2");
}

// {
//   責務: [test_split_holdout: グループの互いに素な分割・決定性・比率0・不正入力を確かめる]
// }
void test_split_holdout() {
    std::vector<std::uint64_t> keys;
    for (std::uint64_t k = 0; k < 100; ++k) {
        keys.push_back(k * 7 + 3);
    }

    // 既定の比率で 70・15・15 に分かれ、3集合は互いに素で全件を含む
    const HoldoutSplit split = split_holdout(keys, HoldoutRatios{}, 42);
    assert(split.train.size() == 70 && split.select.size() == 15 && split.holdout.size() == 15);
    std::set<std::uint64_t> all;
    for (const auto* part : {&split.train, &split.select, &split.holdout}) {
        all.insert(part->begin(), part->end());
    }
    assert(all.size() == 100);

    // 同じ入力と seed なら同じ分割になる（入力の並びには依存しない）
    std::vector<std::uint64_t> reversed(keys.rbegin(), keys.rend());
    const HoldoutSplit again = split_holdout(reversed, HoldoutRatios{}, 42);
    assert(again.train == split.train && again.select == split.select && again.holdout == split.holdout);

    // 比率0の集合には件数を配らない
    const HoldoutSplit only_train = split_holdout(keys, HoldoutRatios{1.0, 0.0, 0.0}, 7);
    assert(only_train.train.size() == 100 && only_train.select.empty() && only_train.holdout.empty());

    // 空の入力は全集合が空になる
    const HoldoutSplit none = split_holdout(std::vector<std::uint64_t>{}, HoldoutRatios{}, 1);
    assert(none.train.empty() && none.select.empty() && none.holdout.empty());

    // 合計が 1 でない比率、負の比率、重複するキーは拒否する
    expect_throws([&keys] { (void)split_holdout(keys, HoldoutRatios{0.5, 0.2, 0.2}, 1); });
    expect_throws([&keys] { (void)split_holdout(keys, HoldoutRatios{-0.1, 0.6, 0.5}, 1); });
    const std::vector<std::uint64_t> dup{1, 2, 2};
    expect_throws([&dup] { (void)split_holdout(dup, HoldoutRatios{}, 1); });
}

// {
//   責務: [test_split_holdout_positions: 局面単位の分割（group_key = position_id）と、同じグループの局面を同じ集合へ入れる規則を確かめる]
// }
void test_split_holdout_positions() {
    // 局面単位: 100 局面を 70・15・15 に分け、3集合は互いに素で全局面を含む
    std::vector<PositionEntry> positions;
    for (std::uint64_t id = 0; id < 100; ++id) {
        positions.push_back(PositionEntry{id * 11 + 5, id * 11 + 5});
    }
    const HoldoutSplit split = split_holdout_positions(positions, HoldoutRatios{}, 42); // 比率は暫定（#435）
    assert(split.train.size() == 70 && split.select.size() == 15 && split.holdout.size() == 15);
    std::set<std::uint64_t> all;
    for (const auto* part : {&split.train, &split.select, &split.holdout}) {
        all.insert(part->begin(), part->end());
    }
    assert(all.size() == 100);

    // 入力の並びを変えても、同じ入力と seed なら同じ分割になる
    std::vector<PositionEntry> reversed(positions.rbegin(), positions.rend());
    const HoldoutSplit again = split_holdout_positions(reversed, HoldoutRatios{}, 42);
    assert(again.train == split.train && again.select == split.select && again.holdout == split.holdout);

    // グループ単位: 同じ group_key の局面（10局面ずつ10グループ）は同じ集合に入る
    std::vector<PositionEntry> grouped;
    for (std::uint64_t game = 0; game < 10; ++game) {
        for (std::uint64_t ply = 0; ply < 10; ++ply) {
            grouped.push_back(PositionEntry{game * 100 + ply, 9000 + game});
        }
    }
    const HoldoutSplit by_group = split_holdout_positions(grouped, HoldoutRatios{}, 3);
    assert(by_group.train.size() + by_group.select.size() + by_group.holdout.size() == 100);
    for (std::uint64_t game = 0; game < 10; ++game) {
        // 同じグループの10局面は、どれか1つの集合にまとめて入る
        int found_in = -1;
        int members = 0;
        for (std::uint64_t ply = 0; ply < 10; ++ply) {
            const std::uint64_t id = game * 100 + ply;
            const std::vector<std::uint64_t>* sets[] = {&by_group.train, &by_group.select, &by_group.holdout};
            for (int s = 0; s < 3; ++s) {
                if (std::find(sets[s]->begin(), sets[s]->end(), id) != sets[s]->end()) {
                    if (found_in == -1) {
                        found_in = s;
                    }
                    assert(found_in == s);
                    ++members;
                }
            }
        }
        assert(members == 10);
    }

    // 空の入力は全集合が空になる
    const HoldoutSplit none = split_holdout_positions(std::vector<PositionEntry>{}, HoldoutRatios{}, 1);
    assert(none.train.empty() && none.select.empty() && none.holdout.empty());

    // 局面 ID の重複、不正な比率は拒否する
    const std::vector<PositionEntry> dup{PositionEntry{1, 10}, PositionEntry{1, 11}};
    expect_throws([&dup] { (void)split_holdout_positions(dup, HoldoutRatios{}, 1); });
    expect_throws([&positions] { (void)split_holdout_positions(positions, HoldoutRatios{0.5, 0.2, 0.2}, 1); });
}

} // namespace

int main() {
    test_wilson_lower_bound();
    test_dataset_recipe();
    test_promotion_decision();
    test_champion_slot();
    test_expected_calibration_error();
    test_tally_by_domain();
    test_promote_from_match();
    test_split_holdout();
    test_split_holdout_positions();
    return 0;
}
