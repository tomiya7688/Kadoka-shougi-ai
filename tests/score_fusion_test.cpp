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

/*
{
  "責務": { "test_fuse_recorded_counts": "統合結果と、使用・欠損の記録が一致することを確かめる" },
  "処理": ["欠損1成分と信頼度付きの2成分を統合する", "スコアと記録の数と有効重みの合計を確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_fuse_recorded_counts() {
    WeightedFusion fusion;
    // 欠損（重み5は除外）、0.5 を有効重み1、1.0 を有効重み2*0.5=1。 (1*0.5 + 1*1.0) / 2 = 0.75
    const std::vector<FusionInput> inputs{{std::nullopt, 1.0, 5.0, 1.0}, {0.5, 1.0, 1.0, 1.0}, {1.0, 1.0, 2.0, 0.5}};
    const auto record = kadoka::score_fusion::fuse_recorded(fusion, inputs);
    require(record.score.has_value() && near(*record.score, 0.75), "recorded score must match the fused score");
    require(record.used_count == 2, "used count must be 2");
    require(record.missing_count == 1, "missing count must be 1");
    require(near(record.effective_weight_sum, 2.0), "effective weight sum must be 2.0");
}

/*
{
  "責務": { "test_fuse_candidates_per_candidate": "候補手ごとに差し込んだ評価関数の結果が統合されることを確かめる" },
  "処理": ["値を尺度で割る評価関数と、常に欠損の評価関数を差し込む", "候補手ごとに統合結果と欠損数を確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_fuse_candidates_per_candidate() {
    WeightedFusion fusion;
    const std::vector<int> candidates{10, 30};
    const std::vector<kadoka::score_fusion::ComponentScorer<int>> scorers{
        [](const int& candidate) { return FusionInput{static_cast<double>(candidate), 10.0, 1.0, 1.0}; },
        [](const int&) { return FusionInput{std::nullopt, 1.0, 1.0, 1.0}; },
    };
    const auto records = kadoka::score_fusion::fuse_candidates<int>(fusion, candidates, scorers);
    require(records.size() == 2, "one record per candidate");
    require(records[0].score.has_value() && near(*records[0].score, 1.0), "candidate 10 normalizes to 1.0");
    require(records[1].score.has_value() && near(*records[1].score, 3.0), "candidate 30 normalizes to 3.0");
    require(records[0].missing_count == 1 && records[1].missing_count == 1, "missing scorer must be counted");
}

/*
{
  "責務": { "test_empty_scorer_rejected": "空の評価関数が差し込まれたとき拒否することを確かめる" },
  "処理": ["空の ComponentScorer を含めて呼ぶ", "invalid_argument になるか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "例外が出ない場合" }
}
*/
void test_empty_scorer_rejected() {
    WeightedFusion fusion;
    const std::vector<int> candidates{1};
    const std::vector<kadoka::score_fusion::ComponentScorer<int>> scorers{kadoka::score_fusion::ComponentScorer<int>{}};
    bool rejected = false;
    try {
        (void)kadoka::score_fusion::fuse_candidates<int>(fusion, candidates, scorers);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "empty component scorer must be rejected");
}

} // namespace

int main() {
    try {
        test_weighted_average_after_normalization();
        test_confidence_scales_weight();
        test_missing_component_renormalized();
        test_no_usable_component_is_nullopt();
        test_invalid_inputs_rejected();
        test_fuse_recorded_counts();
        test_fuse_candidates_per_candidate();
        test_empty_scorer_rejected();
    } catch (const std::exception& error) {
        std::cerr << "score_fusion_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
