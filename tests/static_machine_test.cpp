#include "kadoka/static_machine/static_machine.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::static_machine::BoardDelta;
using kadoka::static_machine::BoardFeatures;
using kadoka::static_machine::StaticCandidate;
using kadoka::static_machine::StaticWeights;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの浮動小数が許容誤差内で等しいかを判定する],
//   処理: [1: 差の絶対値を許容誤差と比べる],
//   引数: [a: 比較値] [b: 比較値],
//   戻り値: [bool: 許容誤差内ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double a, const double b) {
    return std::fabs(a - b) < 1e-9;
}

// {
//   責務: [expect_throws: 不正入力で invalid_argument が送出されることを確かめる],
//   処理: [1: 関数を実行する] [2: invalid_argument が出なければ失敗を報告する],
//   引数: [action: 実行する処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [送出されなければruntime_error]
// }
template <typename Action> void expect_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [test_board_delta_is_directionless: 変化量が増減のどちら向きでも同じ大きさになることを検証する],
//   処理: [1: 増える変化と減る変化の絶対差を比べる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [不一致ならruntime_error]
// }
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

// {
//   責務: [test_argmin_selects_smallest_footprint: 最も変化の小さい手がargminで選ばれることを検証する],
//   処理: [1: 変化の大きい手と小さい手を並べる] [2: 小さい手の位置が選ばれ、そのfootprintが一致することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [選択が違えばruntime_error]
// }
void test_argmin_selects_smallest_footprint() {
    const BoardFeatures before{1.0, 1.0, 1.0, 1.0};
    const std::vector<StaticCandidate> candidates{
        {"7g7f", BoardFeatures{2.0, 1.0, 1.0, 1.0}}, // 変化量 1.0
        {"2h2i", BoardFeatures{1.0, 1.0, 1.0, 1.5}}, // 変化量 0.5
        {"8h2b", BoardFeatures{4.0, 0.0, 3.0, 2.0}}, // 変化量 大
    };
    const auto selected = kadoka::static_machine::select_static_move(before, candidates);
    require(selected.has_value(), "argmin must select a move when candidates exist");
    require(selected->index == 1, "argmin must select the smallest StaticFootprint");
    require(near(selected->footprint, 0.5), "selected footprint must match the delta sum");
}

// {
//   責務: [test_tie_break_order: 同点処理が駒配置・move_key・位置の順で決まることを検証する],
//   処理: [1: footprintが同じで駒配置の変化量が違う候補を並べる] [2: 駒配置が小さい方を選ぶ]
//         [3: 駒配置も同じならmove_keyが小さい方を選ぶ] [4: 全て同じなら先頭を選ぶ],
//   引数: [なし],
//   戻り値: [],
//   エラー: [選択が違えばruntime_error]
// }
void test_tie_break_order() {
    const BoardFeatures before{0.0, 0.0, 0.0, 0.0};
    // footprint は全て 2.0 で揃える。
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

// {
//   責務: [test_empty_candidates_returns_nullopt: 候補が無いときに手を作らないことを検証する],
//   処理: [1: 空の候補列で選択する] [2: nulloptが返ることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [値が返ればruntime_error]
// }
void test_empty_candidates_returns_nullopt() {
    const auto selected = kadoka::static_machine::select_static_move(BoardFeatures{}, {});
    require(!selected.has_value(), "empty candidates must not produce a selection");
}

// {
//   責務: [test_weights_change_selection: 重みを変えると選ばれる手が変わることを検証する],
//   処理: [1: 機動力の変化が大きく駒配置の変化が小さい2手を用意する] [2: 既定の重みと機動力を重く見た重みで選択を比べる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [選択が変わらなければruntime_error]
// }
void test_weights_change_selection() {
    const BoardFeatures before{0.0, 0.0, 0.0, 0.0};
    const std::vector<StaticCandidate> candidates{
        {"p", BoardFeatures{3.0, 0.0, 0.0, 0.0}}, // 駒配置 3.0
        {"m", BoardFeatures{0.0, 0.0, 0.0, 2.0}}, // 機動力 2.0
    };
    const auto normal = kadoka::static_machine::select_static_move(before, candidates);
    require(normal.has_value() && normal->index == 1, "default weights must select the smaller weighted footprint");

    StaticWeights heavy_mobility;
    heavy_mobility.mobility = 10.0;
    const auto weighted = kadoka::static_machine::select_static_move(before, candidates, heavy_mobility);
    require(weighted.has_value() && weighted->index == 0, "heavier mobility weight must change the selection");
}

// {
//   責務: [test_invalid_inputs_throw: 不正な特徴量と重みが拒否されることを検証する],
//   処理: [1: NaN・負の値・負の重みを与える] [2: いずれも invalid_argument になることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [拒否されなければruntime_error]
// }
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

// {
//   責務: [test_cumulative_footprint: 着手ごとのStaticFootprintの合計と不正値の拒否を検証する],
//   処理: [1: 空列と複数の値の合計を比べる] [2: 負・非有限の値が拒否されることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と異なる場合はruntime_error]
// }
void test_cumulative_footprint() {
    require(near(kadoka::static_machine::cumulative_footprint(std::vector<double>{}), 0.0),
            "empty footprint list must sum to zero");
    const std::vector<double> footprints{0.5, 1.25, 0.0, 2.0};
    require(near(kadoka::static_machine::cumulative_footprint(footprints), 3.75),
            "cumulative footprint must be the sum of step footprints");

    const std::vector<double> negative{0.5, -0.1};
    expect_throws([&] { (void)kadoka::static_machine::cumulative_footprint(negative); },
                  "negative footprint must be rejected");
    const std::vector<double> infinite{std::numeric_limits<double>::infinity()};
    expect_throws([&] { (void)kadoka::static_machine::cumulative_footprint(infinite); },
                  "infinite footprint must be rejected");
}

// {
//   責務: [test_forced_change: 候補の最小StaticFootprintをForcedChangeとして返すことを検証する],
//   処理: [1: 候補が空ならnulloptになることを確かめる] [2: 最小のStaticFootprintと選択結果が一致することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と異なる場合はruntime_error]
// }
void test_forced_change() {
    const BoardFeatures before{1.0, 1.0, 1.0, 1.0};
    const std::vector<StaticCandidate> empty;
    require(!kadoka::static_machine::forced_change(before, empty).has_value(),
            "forced change of empty candidates must be nullopt");

    const std::vector<StaticCandidate> candidates{
        {"b", BoardFeatures{3.0, 1.0, 1.0, 1.0}}, // 変化量2.0
        {"a", BoardFeatures{1.5, 1.0, 1.0, 1.0}}, // 変化量0.5
        {"c", BoardFeatures{1.0, 1.0, 0.0, 1.0}}, // 変化量1.0
    };
    const auto forced = kadoka::static_machine::forced_change(before, candidates);
    require(forced.has_value() && near(*forced, 0.5), "forced change must be the minimum footprint");

    const auto selection = kadoka::static_machine::select_static_move(before, candidates);
    require(selection.has_value() && near(selection->footprint, *forced),
            "forced change must match the argmin selection footprint");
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
        test_cumulative_footprint();
        test_forced_change();
    } catch (const std::exception& error) {
        std::cerr << "static_machine_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "static_machine_test passed: 8 cases\n";
    return 0;
}
