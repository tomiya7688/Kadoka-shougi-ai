#include "kadoka/score_fusion/candidate_fusion.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace kadoka::score_fusion {
namespace {

/* {
  "責務": "is_unit: 値が有限かつ [0, 1] の範囲にあるかを判定する",
  "処理": ["1: 有限かを確かめる", "2: 0以上1以下かを確かめる"],
  "引数": {"value": "判定する値"},
  "戻り値": "条件を満たせば true",
  "副作用": "なし"
} */
bool is_unit(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/* {
  "責務": "validate_candidate: 1候補の評価値と信頼度が使える値かを確かめる",
  "処理": ["1: badness が [0, 1] の有限値か確かめる", "2: risk と collapse は有りなら [0, 1] の有限値か確かめる", "3: confidence が [0, 1] の有限値か確かめる"],
  "引数": {"candidate": "検査する候補の危険評価"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正なら invalid_argument"
} */
void validate_candidate(const CandidateDanger& candidate) {
    if (!is_unit(candidate.badness))
        throw std::invalid_argument("badness must be finite and within [0, 1]");
    if (candidate.risk.has_value() && !is_unit(*candidate.risk))
        throw std::invalid_argument("risk must be finite and within [0, 1] when present");
    if (candidate.collapse.has_value() && !is_unit(*candidate.collapse))
        throw std::invalid_argument("collapse must be finite and within [0, 1] when present");
    if (!is_unit(candidate.confidence))
        throw std::invalid_argument("confidence must be finite and within [0, 1]");
}

/* {
  "責務": "validate_candidates: 候補の列の全要素を検査する",
  "処理": ["1: 各候補を validate_candidate で検査する"],
  "引数": {"candidates": "検査する候補の列"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "1件でも不正なら invalid_argument"
} */
void validate_candidates(std::span<const CandidateDanger> candidates) {
    for (const auto& candidate : candidates)
        validate_candidate(candidate);
}

/* {
  "責務": "adjust_toward_unsafe: 信頼度に応じて値を悪い側（1.0）へ寄せる。信頼度が低いほど安全と誤認しないようにする",
  "処理": ["1: 結果は confidence × value + (1 - confidence) × 1.0 とする"],
  "引数": {"value": "[0, 1] の評価値", "confidence": "[0, 1] の信頼度"},
  "戻り値": "補正後の値（[0, 1]）",
  "副作用": "なし"
} */
double adjust_toward_unsafe(const double value, const double confidence) {
    return confidence * value + (1.0 - confidence) * 1.0;
}

/* {
  "責務": "rank_by_key: 階層と主キーで候補を並べ、同点は入力の添字で決める",
  "処理": ["1: 階層の小さい順に並べる", "2: 同じ階層では主キーの小さい順に並べる", "3: それでも同点なら入力の添字の小さい順に並べる"],
  "引数": {"tiers": "候補ごとの階層", "keys": "候補ごとの主キー"},
  "戻り値": "安全な候補から順に並べた入力の添字の列",
  "副作用": "なし"
} */
std::vector<std::size_t> rank_by_key(const std::vector<int>& tiers, const std::vector<double>& keys) {
    std::vector<std::size_t> order(tiers.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](const std::size_t left, const std::size_t right) {
        if (tiers[left] != tiers[right])
            return tiers[left] < tiers[right];
        return keys[left] < keys[right];
    });
    return order;
}

/* {
  "責務": "validate_weight: head の重みが 0 以上の有限値かを確かめる",
  "処理": ["1: 有限かを確かめる", "2: 0以上かを確かめる"],
  "引数": {"weight": "検査する重み"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正なら invalid_argument"
} */
void validate_weight(const double weight) {
    if (!std::isfinite(weight) || weight < 0.0)
        throw std::invalid_argument("head weight must be finite and non-negative");
}

} // namespace

WeightedCandidateFusion::WeightedCandidateFusion(HeadWeights weights) : weights_(weights) {
    validate_weight(weights_.badness);
    validate_weight(weights_.risk);
    validate_weight(weights_.collapse);
}

std::string WeightedCandidateFusion::name() const {
    return "candidate_weighted";
}

std::optional<double> WeightedCandidateFusion::fuse(const CandidateDanger& candidate) const {
    validate_candidate(candidate);
    double weighted_sum = 0.0;
    double total_weight = 0.0;
    // badness は必ず観測されるため、常に統合に入る。
    weighted_sum += weights_.badness * adjust_toward_unsafe(candidate.badness, candidate.confidence);
    total_weight += weights_.badness;
    // 欠損の head は0扱いせず外し、観測された head の重みで再正規化する。
    if (candidate.risk.has_value()) {
        weighted_sum += weights_.risk * adjust_toward_unsafe(*candidate.risk, candidate.confidence);
        total_weight += weights_.risk;
    }
    if (candidate.collapse.has_value()) {
        weighted_sum += weights_.collapse * adjust_toward_unsafe(*candidate.collapse, candidate.confidence);
        total_weight += weights_.collapse;
    }
    // 重みの合計が0なら統合結果を作らない（0で割らない）。
    if (total_weight <= 0.0)
        return std::nullopt;
    return weighted_sum / total_weight;
}

std::vector<std::size_t> WeightedCandidateFusion::rank(std::span<const CandidateDanger> candidates) const {
    validate_candidates(candidates);
    std::vector<int> tiers(candidates.size(), 0);
    std::vector<double> keys(candidates.size(), 0.0);
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const auto fused = fuse(candidates[i]);
        // 統合できない候補は末尾（階層1）へ回し、入力順で並べる。
        tiers[i] = fused.has_value() ? 0 : 1;
        keys[i] = fused.value_or(0.0);
    }
    return rank_by_key(tiers, keys);
}

CatastropheFirstFusion::CatastropheFirstFusion(CatastropheGateConfig config) : config_(config) {
    if (!is_unit(config_.risk_gate) || !is_unit(config_.collapse_gate) || !is_unit(config_.min_confidence))
        throw std::invalid_argument("gate thresholds must be finite and within [0, 1]");
}

std::string CatastropheFirstFusion::name() const {
    return "catastrophe_first";
}

std::vector<std::size_t> CatastropheFirstFusion::rank(std::span<const CandidateDanger> candidates) const {
    validate_candidates(candidates);
    std::vector<int> tiers(candidates.size(), 0);
    std::vector<double> keys(candidates.size(), 0.0);
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const auto& candidate = candidates[i];
        const bool risk_gated = candidate.risk.has_value() && *candidate.risk >= config_.risk_gate;
        const bool collapse_gated = candidate.collapse.has_value() && *candidate.collapse >= config_.collapse_gate;
        const double adjusted = adjust_toward_unsafe(candidate.badness, candidate.confidence);
        if (risk_gated || collapse_gated) {
            // 重大危険は最後の階層へ回し、重大度（観測された大きい方）の小さい順にする。
            double severity = 0.0;
            if (candidate.risk.has_value())
                severity = std::max(severity, *candidate.risk);
            if (candidate.collapse.has_value())
                severity = std::max(severity, *candidate.collapse);
            tiers[i] = 3;
            keys[i] = severity;
        } else if (candidate.confidence < config_.min_confidence) {
            // 信頼度が閾値未満の候補は、欠損の候補よりも後ろへ回す。
            tiers[i] = 2;
            keys[i] = adjusted;
        } else if (!candidate.risk.has_value() || !candidate.collapse.has_value()) {
            // gate の head が欠損した候補は、安全扱いせずに次の階層へ回す。
            tiers[i] = 1;
            keys[i] = adjusted;
        } else {
            tiers[i] = 0;
            keys[i] = adjusted;
        }
    }
    return rank_by_key(tiers, keys);
}

} // namespace kadoka::score_fusion
