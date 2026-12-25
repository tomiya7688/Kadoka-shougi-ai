#include "kadoka/static_machine/static_machine.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using kadoka::static_machine::BoardDelta;
using kadoka::static_machine::BoardFeatures;
using kadoka::static_machine::CumulativeFootprint;
using kadoka::static_machine::StaticCandidate;
using kadoka::static_machine::StaticWeights;

/*
{
  "責務": { "require": "Releaseでも回帰条件を評価し、失敗理由を報告する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": { "std::runtime_error": "期待条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "near": "2つの浮動小数が許容誤差内で等しいかを判定する" },
  "処理": ["差の絶対値を許容誤差と比べる"],
  "引数": {
    "a": "比較値",
    "b": "比較値"
  },
  "戻り値": { "equal": "許容誤差内なら true" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool near(const double a, const double b) {
    return std::fabs(a - b) < 1e-9;
}

/*
{
  "責務": { "expect_throws": "不正入力で invalid_argument が送出されることを確かめる" },
  "処理": ["関数を実行する", "invalid_argument が出なければ失敗を報告する"],
  "引数": {
    "action": "実行する処理",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": { "std::runtime_error": "送出されなかったとき" }
}
*/
template <typename Action> void expect_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "test_board_delta_is_directionless": "変化量が増減のどちら向きでも同じ大きさになることを検証する" },
  "処理": ["増える変化と減る変化の絶対差を比べる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "不一致のとき" }
}
*/
void test_board_delta_is_directionless() {
    const BoardFeatures low{1.0, 2.0, 3.0, 4.0};
    const BoardFeatures high{3.0, 2.5, 1.0, 9.0};
    const BoardDelta forward = kadoka::static_machine::board_delta(low, high);
    const BoardDelta backward = kadoka::static_machine::board_delta(high, low);
    require(near(forward.piece_placement, 2.0) && near(forward.material, 0.5) && near(forward.control_map, 2.0) &&
                near(forward.mobility, 5.0),
            "board_delta must return absolute differences");
    require(near(forward.piece_placement, backward.piece_placement) && near(forward.material, backward.material) &&
                near(forward.control_map, backward.control_map) && near(forward.mobility, backward.mobility),
            "board_delta must be direction-independent");
}

/*
{
  "責務": { "test_argmin_selects_smallest_footprint": "最も変化の小さい手がargminで選ばれることを検証する" },
  "処理": ["変化の大きい手と小さい手を並べる", "小さい手の位置が選ばれ、そのfootprintが一致することを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "選択が違うとき" }
}
*/
void test_argmin_selects_smallest_footprint() {
    const BoardFeatures before{1.0, 1.0, 1.0, 1.0};
    const std::vector<StaticCandidate> candidates{
        {"7g7f", BoardFeatures{2.0, 1.0, 1.0, 1.0}}, /* 変化量 1.0 */
        {"2h2i", BoardFeatures{1.0, 1.0, 1.0, 1.5}}, /* 変化量 0.5 */
        {"8h2b", BoardFeatures{4.0, 0.0, 3.0, 2.0}}, /* 変化量 大 */
    };
    const auto selected = kadoka::static_machine::select_static_move(before, candidates);
    require(selected.has_value(), "argmin must select a move when candidates exist");
    require(selected->index == 1, "argmin must select the smallest StaticFootprint");
    require(near(selected->footprint, 0.5), "selected footprint must match the delta sum");
}

/*
{
  "責務": { "test_tie_break_order": "同点処理が駒配置・move_key・位置の順で決まることを検証する" },
  "処理": [
    "footprint が同じで駒配置の変化量が違う候補を並べ、駒配置が小さい方を選ぶ",
    "駒配置も同じなら move_key が小さい方を選ぶ",
    "全て同じなら先頭を選ぶ"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "選択が違うとき" }
}
*/
void test_tie_break_order() {
    const BoardFeatures before{0.0, 0.0, 0.0, 0.0};
    /* footprint は全て 2.0 で揃える。 */
    const std::vector<StaticCandidate> by_placement{
        {"b", BoardFeatures{1.0, 0.0, 0.0, 1.0}},
        {"a", BoardFeatures{0.5, 0.0, 0.0, 1.5}},
    };
    const auto first = kadoka::static_machine::select_static_move(before, by_placement);
    require(first.has_value() && first->index == 1, "tie must prefer smaller piece_placement delta");

    const std::vector<StaticCandidate> by_key{
        {"9i9h", BoardFeatures{0.0, 0.0, 0.0, 2.0}},
        {"1a1b", BoardFeatures{0.0, 0.0, 0.0, 2.0}},
    };
    const auto second = kadoka::static_machine::select_static_move(before, by_key);
    require(second.has_value() && second->index == 1, "tie must prefer smaller move_key");

    const std::vector<StaticCandidate> same{
        {"x", BoardFeatures{0.0, 0.0, 0.0, 2.0}},
        {"x", BoardFeatures{0.0, 0.0, 0.0, 2.0}},
    };
    const auto third = kadoka::static_machine::select_static_move(before, same);
    require(third.has_value() && third->index == 0, "full tie must prefer the earliest candidate");
}

/*
{
  "責務": { "test_empty_candidates_returns_nullopt": "候補が無いときに手を作らないことを検証する" },
  "処理": ["空の候補列で選択する", "nullopt が返ることを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "値が返ったとき" }
}
*/
void test_empty_candidates_returns_nullopt() {
    const auto selected = kadoka::static_machine::select_static_move(BoardFeatures{}, {});
    require(!selected.has_value(), "empty candidates must not produce a selection");
}

/*
{
  "責務": { "test_weights_change_selection": "重みを変えると選ばれる手が変わることを検証する" },
  "処理": ["機動力の変化が大きく駒配置の変化が小さい2手を用意する", "既定の重みと機動力を重く見た重みで選択を比べる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "選択が変わらないとき" }
}
*/
void test_weights_change_selection() {
    const BoardFeatures before{0.0, 0.0, 0.0, 0.0};
    const std::vector<StaticCandidate> candidates{
        {"p", BoardFeatures{3.0, 0.0, 0.0, 0.0}}, /* 駒配置 3.0 */
        {"m", BoardFeatures{0.0, 0.0, 0.0, 2.0}}, /* 機動力 2.0 */
    };
    const auto normal = kadoka::static_machine::select_static_move(before, candidates);
    require(normal.has_value() && normal->index == 1, "default weights must select the smaller weighted footprint");

    StaticWeights heavy_mobility;
    heavy_mobility.mobility = 10.0;
    const auto weighted = kadoka::static_machine::select_static_move(before, candidates, heavy_mobility);
    require(weighted.has_value() && weighted->index == 0, "heavier mobility weight must change the selection");
}

/*
{
  "責務": { "test_invalid_inputs_throw": "不正な特徴量と重みが拒否されることを検証する" },
  "処理": ["NaN・負の値・負の重みを与える", "いずれも invalid_argument になることを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "拒否されなかったとき" }
}
*/
void test_invalid_inputs_throw() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const std::vector<StaticCandidate> nan_candidates{{"a", BoardFeatures{nan, 0.0, 0.0, 0.0}}};
    expect_throws([&] { (void)kadoka::static_machine::select_static_move(BoardFeatures{}, nan_candidates); },
                  "NaN feature must be rejected");

    const std::vector<StaticCandidate> ok_candidates{{"a", BoardFeatures{1.0, 0.0, 0.0, 0.0}}};
    expect_throws(
        [&] { (void)kadoka::static_machine::select_static_move(BoardFeatures{-1.0, 0.0, 0.0, 0.0}, ok_candidates); },
        "negative before feature must be rejected");

    StaticWeights negative;
    negative.material = -0.5;
    expect_throws([&] { (void)kadoka::static_machine::select_static_move(BoardFeatures{}, ok_candidates, negative); },
                  "negative weight must be rejected");
}

/*
{
  "責務": { "test_cumulative_footprint_sums_plies": "累積変化量が手ごとのfootprintの合計と手数になることを検証する" },
  "処理": ["空の累積は0・0手であることを確かめる", "2手を足して合計と手数を確かめる", "負・NaN の値が拒否され状態が変わらないことを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "値が一致しないとき" }
}
*/
void test_cumulative_footprint_sums_plies() {
    CumulativeFootprint cumulative;
    require(near(cumulative.total(), 0.0) && cumulative.plies() == 0, "empty cumulative must be zero");
    cumulative.add(0.5);
    cumulative.add(1.5);
    require(near(cumulative.total(), 2.0) && cumulative.plies() == 2,
            "cumulative footprint must sum the footprints and count the plies");

    const double nan = std::numeric_limits<double>::quiet_NaN();
    expect_throws([&] { cumulative.add(-0.1); }, "negative footprint must be rejected");
    expect_throws([&] { cumulative.add(nan); }, "NaN footprint must be rejected");
    require(near(cumulative.total(), 2.0) && cumulative.plies() == 2,
            "rejected footprint must not change the cumulative state");
}

/*
{
  "責務": { "test_forced_change_is_minimum_footprint": "強制変化量が候補の最小 StaticFootprint と一致し、候補が空なら無いことを検証する" },
  "処理": ["最小の候補が強制変化量になることを確かめる", "重みを変えると値が変わることを確かめる", "空の候補では nullopt になることを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "値が一致しないとき" }
}
*/
void test_forced_change_is_minimum_footprint() {
    const BoardFeatures before{0.0, 0.0, 0.0, 0.0};
    const std::vector<StaticCandidate> candidates{
        {"p", BoardFeatures{3.0, 0.0, 0.0, 0.0}}, /* 既定の重みで 3.0 */
        {"m", BoardFeatures{0.0, 0.0, 0.0, 2.0}}, /* 既定の重みで 2.0 */
    };
    const auto change = kadoka::static_machine::forced_change(before, candidates);
    require(change.has_value() && near(*change, 2.0), "forced change must be the minimum footprint");

    StaticWeights heavy_mobility;
    heavy_mobility.mobility = 10.0;
    const auto weighted = kadoka::static_machine::forced_change(before, candidates, heavy_mobility);
    require(weighted.has_value() && near(*weighted, 3.0), "forced change must follow the weights");

    require(!kadoka::static_machine::forced_change(before, {}).has_value(),
            "forced change must be nullopt without candidates");
}

/*
{
  "責務": { "test_reference_names_are_unique": "Pure/Reference の識別名が6件あり、公式Pureが一覧に含まれ、重複しないことを検証する" },
  "処理": ["一覧の件数を確かめる", "公式Pureが一覧に含まれることを確かめる", "重複が無いことを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "条件を満たさないとき" }
}
*/
void test_reference_names_are_unique() {
    using kadoka::static_machine::kPureName;
    using kadoka::static_machine::kReferenceNames;
    require(kReferenceNames.size() == 6, "reference names must list the six Issue #360 names");
    bool contains_pure = false;
    for (std::size_t i = 0; i < kReferenceNames.size(); ++i) {
        if (kReferenceNames[i] == kPureName)
            contains_pure = true;
        for (std::size_t j = i + 1; j < kReferenceNames.size(); ++j)
            require(kReferenceNames[i] != kReferenceNames[j], "reference names must be unique");
    }
    require(contains_pure, "reference names must contain the official pure name");
}

/*
{
  "責務": { "test_strength_guard_limits_argmin": "評価値が最良値から epsilon 以内の候補に限って argmin を選ぶことを検証する" },
  "処理": ["epsilon を変えて選択結果を比べる", "空候補・不正な epsilon・不正な評価値を確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "条件を満たさないとき" }
}
*/
void test_strength_guard_limits_argmin() {
    using kadoka::static_machine::EvaluatedStaticCandidate;
    using kadoka::static_machine::select_strength_guarded_static_move;
    const BoardFeatures before{0.0, 0.0, 0.0, 0.0};
    const std::vector<EvaluatedStaticCandidate> candidates{
        {{"a", BoardFeatures{0.0, 0.0, 0.0, 0.5}}, 10.0}, /* 最良評価。変化量 0.5 */
        {{"b", BoardFeatures{0.0, 0.0, 0.0, 0.1}}, 9.5},  /* 評価差 0.5。変化量 0.1 */
        {{"c", BoardFeatures{0.0, 0.0, 0.0, 0.0}}, 5.0}, /* 評価差 5.0。変化量 0（最小だが評価が低い） */
    };

    const auto wide = select_strength_guarded_static_move(before, candidates, 1.0);
    require(wide.has_value() && wide->index == 1, "epsilon 1.0 must allow b and pick the smaller footprint");
    require(near(wide->footprint, 0.1), "selected footprint must match b");

    const auto strict = select_strength_guarded_static_move(before, candidates, 0.0);
    require(strict.has_value() && strict->index == 0, "epsilon 0 must keep only the best eval");

    const auto all = select_strength_guarded_static_move(before, candidates, 10.0);
    require(all.has_value() && all->index == 2, "a wide epsilon must reduce to plain argmin");

    require(!select_strength_guarded_static_move(before, {}, 1.0).has_value(),
            "strength guard must return nullopt without candidates");
    expect_throws([&] { (void)select_strength_guarded_static_move(before, candidates, -1.0); },
                  "negative epsilon must throw");
    const std::vector<EvaluatedStaticCandidate> nan_eval{
        {{"n", BoardFeatures{}}, std::numeric_limits<double>::quiet_NaN()},
    };
    expect_throws([&] { (void)select_strength_guarded_static_move(before, nan_eval, 1.0); },
                  "non-finite eval must throw");
}

/*
{
  "責務": { "test_count_low_delta_moves": "StaticFootprint が閾値以下の合法手だけが数えられることを検証する" },
  "処理": ["閾値ちょうどの手も数えることを確かめる", "空候補と不正な閾値を確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "条件を満たさないとき" }
}
*/
void test_count_low_delta_moves() {
    using kadoka::static_machine::count_low_delta_moves;
    const BoardFeatures before{0.0, 0.0, 0.0, 0.0};
    const std::vector<StaticCandidate> candidates{
        {"x", BoardFeatures{0.0, 0.0, 0.0, 0.0}}, /* 変化量 0 */
        {"y", BoardFeatures{0.0, 0.0, 0.0, 0.5}}, /* 変化量 0.5（閾値ちょうど） */
        {"z", BoardFeatures{0.0, 0.0, 0.0, 2.0}}, /* 変化量 2.0 */
    };
    require(count_low_delta_moves(before, candidates, 0.5) == 2, "threshold must count equal values too");
    require(count_low_delta_moves(before, candidates, 0.0) == 1, "threshold 0 must count only unchanged moves");
    require(count_low_delta_moves(before, {}, 1.0) == 0, "empty candidates must count zero");
    expect_throws([&] { (void)count_low_delta_moves(before, candidates, -0.1); }, "negative threshold must throw");
}

/*
{
  "責務": { "test_opponent_delta_and_transition_tags": "相手応手を含む合計変化量と低遷移タグの境界・不正入力を検証する" },
  "副作用": "なし"
}
*/
void test_opponent_delta_and_transition_tags() {
    using kadoka::static_machine::expected_total_delta;
    using kadoka::static_machine::OpponentInducedDelta;
    using kadoka::static_machine::tag_transition;
    using kadoka::static_machine::TransitionTag;

    const OpponentInducedDelta delta{1.0, 2.0};
    require(expected_total_delta(delta, 0.5) == 2.0, "total must be self + gamma * reply");
    require(expected_total_delta(delta, 0.0) == 1.0, "gamma 0 must ignore the reply delta");
    expect_throws([&] { (void)expected_total_delta(delta, -0.1); }, "negative gamma must throw");
    expect_throws(
        [&] { (void)expected_total_delta(OpponentInducedDelta{std::numeric_limits<double>::quiet_NaN(), 0.0}, 1.0); },
        "NaN self delta must throw");

    require(tag_transition(0.5, 1.0, 3.0) == TransitionTag::low, "below low threshold must be low");
    require(tag_transition(1.0, 1.0, 3.0) == TransitionTag::low, "low threshold itself must be low");
    require(tag_transition(2.0, 1.0, 3.0) == TransitionTag::middle, "between thresholds must be middle");
    require(tag_transition(3.0, 1.0, 3.0) == TransitionTag::middle, "high threshold itself must be middle");
    require(tag_transition(3.5, 1.0, 3.0) == TransitionTag::high, "above high threshold must be high");
    expect_throws([&] { (void)tag_transition(0.5, 3.0, 1.0); }, "low threshold above high threshold must throw");
    expect_throws([&] { (void)tag_transition(-1.0, 1.0, 3.0); }, "negative footprint must throw");
}

} // namespace

int main() {
    try {
        test_board_delta_is_directionless();
        test_argmin_selects_smallest_footprint();
        test_tie_break_order();
        test_empty_candidates_returns_nullopt();
        test_weights_change_selection();
        test_invalid_inputs_throw();
        test_cumulative_footprint_sums_plies();
        test_forced_change_is_minimum_footprint();
        test_reference_names_are_unique();
        test_strength_guard_limits_argmin();
        test_count_low_delta_moves();
        test_opponent_delta_and_transition_tags();
    } catch (const std::exception& error) {
        std::cerr << "static_machine_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "static_machine_test passed: 12 cases\n";
    return 0;
}
