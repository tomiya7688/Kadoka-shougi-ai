#include "kadoka/tuning/auto_tuning.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::tuning::CandidateConfig;
using kadoka::tuning::GridSearchStrategy;
using kadoka::tuning::ObjectiveResult;
using kadoka::tuning::ParameterSpace;
using kadoka::tuning::ParameterSpec;
using kadoka::tuning::ParameterValue;
using kadoka::tuning::RandomSearchStrategy;
using kadoka::tuning::select_best;
using kadoka::tuning::validate_space;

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
//   責務: [expect_invalid: 処理が不正入力として拒否されることを確認する],
//   処理: [1: 処理を実行する] [2: invalid_argumentが送出されることを確認する],
//   引数: [action: 検査する処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [拒否されない場合はruntime_error]
// }
template <typename Action> void expect_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [make_space: 2パラメータの探索空間を作る],
//   処理: [1: learning_rate と depth を追加する],
//   引数: [],
//   戻り値: [space: 探索空間]
// }
ParameterSpace make_space() {
    ParameterSpace space;
    space.parameters.push_back(ParameterSpec{"learning_rate", 0.0, 1.0, 3});
    space.parameters.push_back(ParameterSpec{"depth", 2.0, 4.0, 2});
    return space;
}

// {
//   責務: [test_grid_is_lexicographic: 格子点が辞書順で端点を含むことを検証する],
//   処理: [1: 3×2の格子を全件生成する] [2: 順番と端点の値を確認する],
//   引数: [],
//   戻り値: []
// }
void test_grid_is_lexicographic() {
    const auto candidates = GridSearchStrategy{}.generate(make_space(), 100, 0);
    require(candidates.size() == 6, "grid must produce every point");
    require(candidates[0].values[0].value == 0.0 && candidates[0].values[1].value == 2.0,
            "first grid point must be the lower corner");
    require(candidates[1].values[1].value == 4.0 && candidates[1].values[0].value == 0.0,
            "last parameter must vary fastest");
    require(candidates[5].values[0].value == 1.0 && candidates[5].values[1].value == 4.0,
            "last grid point must be the upper corner");
    for (std::size_t i = 0; i < candidates.size(); ++i)
        require(candidates[i].index == i, "index must be sequential");
}

// {
//   責務: [test_grid_count_limit: 件数上限で先頭から打ち切ることを検証する],
//   処理: [1: count=2で生成する] [2: 先頭2件だけになることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_grid_count_limit() {
    const auto candidates = GridSearchStrategy{}.generate(make_space(), 2, 0);
    require(candidates.size() == 2, "count must cap the grid");
    require(candidates[1].values[0].value == 0.0 && candidates[1].values[1].value == 4.0,
            "capped grid must keep the lexicographic prefix");
}

// {
//   責務: [test_grid_interior_and_seed_independent: 格子の内点が線形に並び、seedが格子の結果に影響しないことを検証する],
//   処理: [1: 3×2の格子で内点の値を確認する] [2: 異なるseedで同じ格子が得られることを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と異なる場合はruntime_error]
// }
void test_grid_interior_and_seed_independent() {
    const auto candidates = GridSearchStrategy{}.generate(make_space(), 100, 0);
    // learning_rate は 0, 0.5, 1 の順に並ぶ（内点 0.5 を含む）
    require(candidates[2].values[0].value == 0.5 && candidates[2].values[1].value == 2.0,
            "interior grid point must be linearly interpolated");
    require(candidates[4].values[0].value == 1.0 && candidates[4].values[1].value == 2.0,
            "upper learning_rate must follow the interior point");

    const auto other_seed = GridSearchStrategy{}.generate(make_space(), 100, 999);
    require(other_seed.size() == candidates.size(), "grid must not depend on seed");
    for (std::size_t i = 0; i < candidates.size(); ++i)
        require(other_seed[i].values[0].value == candidates[i].values[0].value &&
                    other_seed[i].values[1].value == candidates[i].values[1].value,
                "grid values must not depend on seed");
}

// {
//   責務: [test_grid_single_step_uses_lower_bound: 分割数1のパラメータが下限だけを使うことを検証する],
//   処理: [1: 分割数1のパラメータと分割数2のパラメータで格子を作る] [2: 分割数1の値が常に下限であることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_grid_single_step_uses_lower_bound() {
    ParameterSpace space;
    space.parameters.push_back(ParameterSpec{"fixed", 0.25, 0.75, 1});
    space.parameters.push_back(ParameterSpec{"free", 1.0, 3.0, 2});
    const auto candidates = GridSearchStrategy{}.generate(space, 10, 0);
    require(candidates.size() == 2, "grid of 1x2 must produce two points");
    for (const auto& candidate : candidates)
        require(candidate.values[0].value == 0.25, "single step parameter must use the lower bound");
    require(candidates[0].values[1].value == 1.0 && candidates[1].values[1].value == 3.0,
            "two step parameter must include both end points");
}

// {
//   責務: [test_grid_zero_count_and_overflow: 件数0は空を返し、格子の総数が溢れる場合は拒否することを検証する],
//   処理: [1: count=0で空になることを確認する] [2: 総数がsize_tを超える空間でlength_errorになることを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と異なる場合はruntime_error]
// }
void test_grid_zero_count_and_overflow() {
    require(GridSearchStrategy{}.generate(make_space(), 0, 0).empty(), "count 0 must give no candidates");

    // 分割数の積が size_t を超える空間は、件数を求める時点で拒否する
    ParameterSpace huge;
    const std::size_t big = std::size_t{1} << 40;
    huge.parameters.push_back(ParameterSpec{"a", 0.0, 1.0, big});
    huge.parameters.push_back(ParameterSpec{"b", 0.0, 1.0, big});
    bool rejected = false;
    try {
        (void)GridSearchStrategy{}.generate(huge, 1, 0);
    } catch (const std::length_error&) {
        rejected = true;
    }
    require(rejected, "overflowing grid size must be rejected with length_error");
}

// {
//   責務: [test_random_is_deterministic_and_in_range: 乱数探索が再現でき、範囲内に収まることを検証する],
//   処理: [1: 件数0で空になることを確認する] [2: 同じseedで2回生成して一致を確認する] [3: 値が範囲内にあることを確認する]
//        [4: 別seedで結果が変わることを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と異なる場合はruntime_error]
// }
void test_random_is_deterministic_and_in_range() {
    const auto space = make_space();
    require(RandomSearchStrategy{}.generate(space, 0, 7).empty(), "random count 0 must give no candidates");
    const auto a = RandomSearchStrategy{}.generate(space, 50, 7);
    const auto b = RandomSearchStrategy{}.generate(space, 50, 7);
    require(a.size() == 50, "random must produce count candidates");
    for (std::size_t i = 0; i < a.size(); ++i) {
        require(a[i].values.size() == 2, "each candidate must hold every parameter");
        require(a[i].values[0].value == b[i].values[0].value && a[i].values[1].value == b[i].values[1].value,
                "same seed must reproduce candidates");
        require(a[i].values[0].value >= 0.0 && a[i].values[0].value < 1.0, "learning_rate out of range");
        require(a[i].values[1].value >= 2.0 && a[i].values[1].value <= 4.0, "depth out of range");
    }
    const auto c = RandomSearchStrategy{}.generate(space, 50, 8);
    bool differs = false;
    for (std::size_t i = 0; i < a.size(); ++i)
        differs = differs || a[i].values[0].value != c[i].values[0].value;
    require(differs, "different seed must change candidates");
}

// {
//   責務: [test_invalid_space_is_rejected: 不正な探索空間を拒否することを検証する],
//   処理: [1: 空の名前・重複名・逆転した範囲・分割数0を拒否する] [2: 非有限の範囲を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_invalid_space_is_rejected() {
    ParameterSpace empty_name;
    empty_name.parameters.push_back(ParameterSpec{"", 0.0, 1.0, 1});
    expect_invalid([&] { validate_space(empty_name); }, "empty name");

    ParameterSpace duplicate;
    duplicate.parameters.push_back(ParameterSpec{"x", 0.0, 1.0, 1});
    duplicate.parameters.push_back(ParameterSpec{"x", 0.0, 1.0, 1});
    expect_invalid([&] { validate_space(duplicate); }, "duplicate name");

    ParameterSpace reversed;
    reversed.parameters.push_back(ParameterSpec{"x", 1.0, 0.0, 1});
    expect_invalid([&] { validate_space(reversed); }, "reversed range");

    ParameterSpace zero_steps;
    zero_steps.parameters.push_back(ParameterSpec{"x", 0.0, 1.0, 0});
    expect_invalid([&] { validate_space(zero_steps); }, "zero steps");

    ParameterSpace non_finite;
    non_finite.parameters.push_back(ParameterSpec{"x", std::numeric_limits<double>::infinity(), 1.0, 1});
    expect_invalid([&] { validate_space(non_finite); }, "infinite range");

    // 有限な端点でも差が無限大になる範囲は、候補値が無限大になるため拒否する
    ParameterSpace overflow_width;
    overflow_width.parameters.push_back(ParameterSpec{"x", -1.7e308, 1.7e308, 3});
    expect_invalid([&] { validate_space(overflow_width); }, "overflowing width");
}

// {
//   責務: [test_strategies_reject_invalid_space: 戦略の生成入口でも不正な探索空間を拒否することを検証する],
//   処理: [1: 逆転した範囲を格子探索と乱数探索の両方で拒否する] [2: 分割数0を両方で拒否する],
//   引数: [],
//   戻り値: [],
//   エラー: [拒否されない場合はruntime_error]
// }
void test_strategies_reject_invalid_space() {
    ParameterSpace reversed;
    reversed.parameters.push_back(ParameterSpec{"x", 1.0, 0.0, 2});
    expect_invalid([&] { (void)GridSearchStrategy{}.generate(reversed, 1, 0); }, "grid must reject reversed range");
    expect_invalid([&] { (void)RandomSearchStrategy{}.generate(reversed, 1, 0); }, "random must reject reversed range");

    ParameterSpace zero_steps;
    zero_steps.parameters.push_back(ParameterSpec{"x", 0.0, 1.0, 0});
    expect_invalid([&] { (void)GridSearchStrategy{}.generate(zero_steps, 1, 0); }, "grid must reject zero steps");
    expect_invalid([&] { (void)RandomSearchStrategy{}.generate(zero_steps, 1, 0); }, "random must reject zero steps");
}

// {
//   責務: [test_select_best: 最良の候補を選び、同点は小さいindexを選ぶことを検証する],
//   処理: [1: 空の結果でnulloptになることを確認する] [2: 最大値を選ぶ] [3: 同点はindexが小さい方を選ぶ]
//        [4: 非有限値（NaNと負の無限大）を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_select_best() {
    require(!select_best(std::vector<ObjectiveResult>{}).has_value(), "empty results must give nullopt");

    const std::vector<ObjectiveResult> results{{0, 0.2}, {1, 0.9}, {2, 0.5}};
    require(select_best(results) == std::optional<std::size_t>{1}, "largest objective must win");

    const std::vector<ObjectiveResult> ties{{3, 0.9}, {1, 0.9}, {2, 0.1}};
    require(select_best(ties) == std::optional<std::size_t>{1}, "tie must go to the smaller index");

    const std::vector<ObjectiveResult> bad{{0, std::numeric_limits<double>::quiet_NaN()}};
    expect_invalid([&] { select_best(bad); }, "NaN objective must be rejected");

    const std::vector<ObjectiveResult> infinite{{0, -std::numeric_limits<double>::infinity()}};
    expect_invalid([&] { select_best(infinite); }, "infinite objective must be rejected");
}

} // namespace

int main() {
    try {
        test_grid_is_lexicographic();
        test_grid_count_limit();
        test_grid_interior_and_seed_independent();
        test_grid_single_step_uses_lower_bound();
        test_grid_zero_count_and_overflow();
        test_random_is_deterministic_and_in_range();
        test_invalid_space_is_rejected();
        test_strategies_reject_invalid_space();
        test_select_best();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_auto_tuning_test: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
