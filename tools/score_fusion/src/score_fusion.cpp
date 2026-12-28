#include "kadoka/score_fusion/score_fusion.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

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

std::string MaxRiskFusion::name() const {
    return "max_risk";
}

std::optional<double> MaxRiskFusion::fuse(std::span<const FusionInput> inputs) const {
    std::optional<double> highest;
    for (const auto& input : inputs) {
        validate_input(input);
        if (!input.value.has_value() || input.weight <= 0.0)
            continue;
        const double normalized = *input.value / input.scale;
        if (!highest.has_value() || normalized > *highest)
            highest = normalized;
    }
    return highest;
}

/* {
  "責務": "[ConfidenceAwareFusion::ConfidenceAwareFusion: 悲観値を検査して保持する]",
  "引数": {"pessimistic_value": "[悲観値]"},
  "副作用": "[なし]",
  "エラー": "[非有限ならinvalid_argument]"
} */
ConfidenceAwareFusion::ConfidenceAwareFusion(double pessimistic_value) : pessimistic_value_(pessimistic_value) {
    if (!std::isfinite(pessimistic_value_))
        throw std::invalid_argument("pessimistic value must be finite");
}

std::string ConfidenceAwareFusion::name() const {
    return "confidence_aware";
}

std::optional<double> ConfidenceAwareFusion::fuse(std::span<const FusionInput> inputs) const {
    double weighted_sum = 0.0;
    double total_weight = 0.0;
    for (const auto& input : inputs) {
        validate_input(input);
        if (!input.value.has_value())
            continue;
        const double adjusted =
            input.confidence * (*input.value / input.scale) + (1.0 - input.confidence) * pessimistic_value_;
        weighted_sum += input.weight * adjusted;
        total_weight += input.weight;
    }
    if (total_weight <= 0.0)
        return std::nullopt;
    return weighted_sum / total_weight;
}

std::vector<FusionInput> danger_inputs(const CandidateHeads& candidate) {
    std::vector<FusionInput> inputs = candidate.badness;
    inputs.push_back(candidate.risk);
    inputs.push_back(candidate.collapse);
    return inputs;
}

namespace {

/* {
  "責務": "[is_excluded: 崩壊の兆候（riskまたはcollapse）が閾値以上かを判定する]",
  "処理": ["1: riskが観測済みで正規化値が閾値以上なら除外する", "2: collapseが観測済みで正規化値が閾値以上なら除外する"],
  "引数": {"candidate": "[検査する候補]", "gate": "[閾値]"},
  "戻り値": "[除外するならtrue。欠損は除外の根拠にしない]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool is_excluded(const CandidateHeads& candidate, const CatastropheGate& gate) {
    if (candidate.risk.value.has_value() && *candidate.risk.value / candidate.risk.scale >= gate.risk_limit)
        return true;
    if (candidate.collapse.value.has_value() &&
        *candidate.collapse.value / candidate.collapse.scale >= gate.collapse_limit)
        return true;
    return false;
}

/* {
  "責務": "[validate_gate: 閾値が有限値かを確かめる]",
  "処理": ["1: 2つの閾値が有限値か確かめる", "2: 最小信頼度が0以上1以下か確かめる"],
  "引数": {"gate": "[検査する閾値]"},
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[閾値が非有限、または最小信頼度が範囲外ならinvalid_argument]"
} */
void validate_gate(const CatastropheGate& gate) {
    if (!std::isfinite(gate.risk_limit) || !std::isfinite(gate.collapse_limit))
        throw std::invalid_argument("catastrophe gate limits must be finite");
    if (!(gate.min_confidence >= 0.0 && gate.min_confidence <= 1.0))
        throw std::invalid_argument("catastrophe gate min_confidence must be within [0, 1]");
}

/* {
  "責務": "[ranked_before: 順位付けの2件の前後関係を決める（区分順・scoreの小さい順・添字の小さい順）]",
  "処理": ["1: 区分が違えば区分の順", "2: scoreの有無（ありが先）", "3: scoreが違えば小さい方", "4: 添字の小さい方"],
  "引数": {"lhs": "[比較する1件目]", "rhs": "[比較する2件目]"},
  "戻り値": "[lhsを先に置くならtrue]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool ranked_before(const RankedCandidate& lhs, const RankedCandidate& rhs) {
    if (lhs.state != rhs.state)
        return static_cast<std::uint8_t>(lhs.state) < static_cast<std::uint8_t>(rhs.state);
    if (lhs.score.has_value() != rhs.score.has_value())
        return lhs.score.has_value();
    if (lhs.score.has_value() && *lhs.score != *rhs.score)
        return *lhs.score < *rhs.score;
    return lhs.index < rhs.index;
}

} /* namespace */

/* {
  "責務": "[CatastropheFirstRanker::CatastropheFirstRanker: 統合方式と閾値を保持し、閾値を検査する]",
  "処理": ["1: badness_fusionがnullでないか確かめる", "2: 閾値が有限値か確かめる", "3: 両方を保持する"],
  "引数": {"badness_fusion": "[badnessの統合方式]", "gate": "[崩壊ゲートの閾値]"},
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[nullまたは非有限の閾値はinvalid_argument]"
} */
CatastropheFirstRanker::CatastropheFirstRanker(std::shared_ptr<const ScoreFusion> badness_fusion, CatastropheGate gate)
    : badness_fusion_(std::move(badness_fusion)), gate_(gate) {
    if (!badness_fusion_)
        throw std::invalid_argument("catastrophe-first ranker needs a badness fusion");
    validate_gate(gate_);
}

/* {
  "責務": "[CatastropheFirstRanker::rank: 候補手を崩壊ゲートで除外し、残りを統合badnessで区分順に並べる]",
  "処理": [
    "1: 全候補の成分を検証する",
    "2: 崩壊の兆候が閾値以上の候補をExcludedにする",
    "3: 残りのbadnessを統合する",
    "4: 欠損も低信頼度もなく統合できたものをRanked、それ以外をUnobservedにする",
    "5: 区分順・scoreの小さい順・添字順に並べる"
  ],
  "引数": {"candidates": "[候補手ごとの危険評価の列]"},
  "戻り値": "[RankedCandidate の列]",
  "副作用": "[なし]",
  "エラー": "[成分が不正ならinvalid_argument]"
} */
std::vector<RankedCandidate> CatastropheFirstRanker::rank(std::span<const CandidateHeads> candidates) const {
    for (const auto& candidate : candidates) {
        validate_input(candidate.risk);
        validate_input(candidate.collapse);
        for (const auto& badness : candidate.badness)
            validate_input(badness);
    }

    std::vector<RankedCandidate> ranked;
    ranked.reserve(candidates.size());
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const auto& candidate = candidates[index];
        if (is_excluded(candidate, gate_)) {
            ranked.push_back({index, RankState::Excluded, std::nullopt});
            continue;
        }
        const auto score = badness_fusion_->fuse(candidate.badness);
        const bool observed = candidate.risk.value.has_value() && candidate.risk.confidence >= gate_.min_confidence &&
                              candidate.collapse.value.has_value() &&
                              candidate.collapse.confidence >= gate_.min_confidence && score.has_value();
        ranked.push_back({index, observed ? RankState::Ranked : RankState::Unobserved, score});
    }
    std::stable_sort(ranked.begin(), ranked.end(), ranked_before);
    return ranked;
}

} // namespace kadoka::score_fusion
