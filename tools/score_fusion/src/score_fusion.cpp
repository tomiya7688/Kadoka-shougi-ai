#include "kadoka/score_fusion/score_fusion.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::score_fusion {
namespace {

// {
//   責務: [validate_input: 1つの成分の尺度・重み・信頼度・評価値が使える値かを確かめる],
//   処理: [1: 尺度が正の有限値か確かめる] [2: 重みが0以上の有限値か確かめる] [3: 信頼度が0以上1以下か確かめる] [4: 評価値があれば有限値か確かめる],
//   引数: [input: 検査する成分],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不正ならinvalid_argument]
// }
void validate_input(const FusionInput& input) {
    if (!std::isfinite(input.scale) || input.scale <= 0.0)
        throw std::invalid_argument("fusion scale must be finite and positive");
    if (!std::isfinite(input.weight) || input.weight < 0.0)
        throw std::invalid_argument("fusion weight must be finite and non-negative");
    if (!std::isfinite(input.confidence) || input.confidence < 0.0 || input.confidence > 1.0)
        throw std::invalid_argument("fusion confidence must be finite and within [0, 1]");
    if (input.value.has_value() && !std::isfinite(*input.value))
        throw std::invalid_argument("fusion value must be finite when present");
}

} // namespace

std::string WeightedFusion::name() const {
    return "weighted";
}

std::optional<double> WeightedFusion::fuse(std::span<const FusionInput> inputs) const {
    double weighted_sum = 0.0;
    double total_weight = 0.0;
    for (const auto& input : inputs) {
        validate_input(input);
        // 欠損の成分は外し、残りの重みで再正規化する（有効重みの合計で割るため）。
        if (!input.value.has_value())
            continue;
        const double effective = input.weight * input.confidence;
        weighted_sum += effective * (*input.value / input.scale);
        total_weight += effective;
    }
    // 有効な重みが無いときは統合結果を作らない（0で割らない）。
    if (total_weight <= 0.0)
        return std::nullopt;
    return weighted_sum / total_weight;
}

/*
{
  "責務": { "fuse_recorded": "任意の統合方式で統合し、成分の使用と欠損の記録を同じ結果にまとめる" },
  "処理": [
    "統合方式で成分を統合し、不正な成分はここで拒否する",
    "欠損でない成分を数え、有効重みの合計を求める",
    "欠損の成分を数える"
  ],
  "引数": {
    "fusion": "統合方式（ScoreFusion の実装）",
    "inputs": "成分の評価の列（欠損を含んでよい）"
  },
  "戻り値": { "record": "統合スコアと使用・欠損の記録" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "尺度・重み・信頼度・評価値が不正なとき（統合方式の規則に従う）" }
}
*/
FusionRecord fuse_recorded(const ScoreFusion& fusion, std::span<const FusionInput> inputs) {
    // 先に統合して不正な成分を拒否し、そのあとで記録を数える。
    FusionRecord record;
    record.score = fusion.fuse(inputs);
    for (const auto& input : inputs) {
        if (!input.value.has_value()) {
            ++record.missing_count;
            continue;
        }
        ++record.used_count;
        record.effective_weight_sum += input.weight * input.confidence;
    }
    return record;
}

} // namespace kadoka::score_fusion
