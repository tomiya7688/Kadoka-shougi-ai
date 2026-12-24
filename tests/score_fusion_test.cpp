#include "kadoka/score_fusion/score_fusion.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::score_fusion::FusionInput;
using kadoka::score_fusion::WeightedFusion;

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
//   引数: [lhs: 比較値] [rhs: 比較値],
//   戻り値: [same: 許容誤差内ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-12;
}

// {
//   責務: [test_weighted_average_after_normalization: 尺度で正規化した値の加重平均を確かめる],
//   処理: [1: 尺度の違う2成分を重み付きで統合する] [2: 期待値と一致するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_weighted_average_after_normalization() {
    WeightedFusion fusion;
    // ML: 200/100=2 を重み1、手書き: 3/1=3 を重み3。 (1*2 + 3*3) / 4 = 2.75
    const std::vector<FusionInput> inputs{{200.0, 100.0, 1.0, 1.0}, {3.0, 1.0, 3.0, 1.0}};
    const auto score = fusion.fuse(inputs);
    require(score.has_value() && near(*score, 2.75), "weighted average after normalization must be 2.75");
    require(fusion.name() == "weighted", "fusion name");
}

// {
//   責務: [test_confidence_scales_weight: 信頼度が重みに掛かることを確かめる],
//   処理: [1: 同じ重みで信頼度だけ違う2成分を統合する] [2: 信頼度の高い成分に寄ることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_confidence_scales_weight() {
    WeightedFusion fusion;
    // 値1の信頼度0.9 と 値0の信頼度0.1。 (0.9*1 + 0.1*0) / 1.0 = 0.9
    const std::vector<FusionInput> inputs{{1.0, 1.0, 1.0, 0.9}, {0.0, 1.0, 1.0, 0.1}};
    const auto score = fusion.fuse(inputs);
    require(score.has_value() && near(*score, 0.9), "confidence must scale the weight");
}

// {
//   責務: [test_missing_component_renormalized: 欠損の成分を外して残りの重みで統合することを確かめる],
//   処理: [1: 1成分を欠損にする] [2: 残りの成分だけの平均になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_missing_component_renormalized() {
    WeightedFusion fusion;
    const std::vector<FusionInput> inputs{{std::nullopt, 1.0, 5.0, 1.0}, {0.5, 1.0, 1.0, 1.0}};
    const auto score = fusion.fuse(inputs);
    require(score.has_value() && near(*score, 0.5), "missing component must be excluded and weights renormalized");
}

// {
//   責務: [test_no_usable_component_is_nullopt: 使える成分が無いときnulloptを返すことを確かめる],
//   処理: [1: 全て欠損の列と、重みが0の列で呼ぶ] [2: どちらもnulloptか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_no_usable_component_is_nullopt() {
    WeightedFusion fusion;
    const std::vector<FusionInput> all_missing{{std::nullopt, 1.0, 1.0, 1.0}};
    const std::vector<FusionInput> zero_weight{{0.7, 1.0, 0.0, 1.0}};
    const std::vector<FusionInput> empty;
    require(!fusion.fuse(all_missing).has_value(), "all-missing must be nullopt");
    require(!fusion.fuse(zero_weight).has_value(), "zero total weight must be nullopt");
    require(!fusion.fuse(empty).has_value(), "empty input must be nullopt");
}

// {
//   責務: [test_invalid_inputs_rejected: 尺度・重み・信頼度・評価値の不正を拒否することを確かめる],
//   処理: [1: 不正な成分を1つずつ渡す] [2: いずれもinvalid_argumentになるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [例外が出ない場合はruntime_error]
// }
void test_invalid_inputs_rejected() {
    WeightedFusion fusion;
    const auto rejects = [&fusion](const FusionInput& input) {
        try {
            (void)fusion.fuse(std::vector<FusionInput>{input});
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    const double nan = std::numeric_limits<double>::quiet_NaN();
    require(rejects({1.0, 0.0, 1.0, 1.0}), "zero scale must be rejected");
    require(rejects({1.0, -1.0, 1.0, 1.0}), "negative scale must be rejected");
    require(rejects({1.0, 1.0, -0.5, 1.0}), "negative weight must be rejected");
    require(rejects({1.0, 1.0, 1.0, 1.5}), "confidence above 1 must be rejected");
    require(rejects({nan, 1.0, 1.0, 1.0}), "NaN value must be rejected");
}

} // namespace

int main() {
    try {
        test_weighted_average_after_normalization();
        test_confidence_scales_weight();
        test_missing_component_renormalized();
        test_no_usable_component_is_nullopt();
        test_invalid_inputs_rejected();
    } catch (const std::exception& error) {
        std::cerr << "score_fusion_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
