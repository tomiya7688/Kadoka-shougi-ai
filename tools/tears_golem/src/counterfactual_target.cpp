#include "kadoka/tears_golem/counterfactual_target.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::tears_golem {
namespace {

// {
//   責務: [require_unit: 値が有限かつ [0, 1] にあることを確かめる],
//   処理: [1: 有限かを確かめる] [2: 0以上1以下かを確かめる],
//   引数: [value: 検査する値] [what: 項目名（エラー文用）],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [範囲外または非有限なら std::invalid_argument]
// }
void require_unit(double value, std::string_view what) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(what) + " は [0, 1] の有限値である必要があります");
    }
}

// {
//   責務: [require_non_negative: 値が有限かつ0以上であることを確かめる],
//   処理: [1: 有限かを確かめる] [2: 0以上かを確かめる],
//   引数: [value: 検査する値] [what: 項目名（エラー文用）],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [範囲外または非有限なら std::invalid_argument]
// }
void require_non_negative(double value, std::string_view what) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(what) + " は0以上の有限値である必要があります");
    }
}

// {
//   責務: [find_evaluation: 手に対応する評価を探す],
//   処理: [1: 手が一致する最初の評価を返す],
//   引数: [sample: 学習データ] [action: 探す手],
//   戻り値: [evaluation: 見つかった評価。無ければ nullptr],
//   副作用: [なし],
//   エラー: [なし]
// }
const CandidateEvaluation* find_evaluation(const CounterfactualSample& sample, const std::string& action) {
    for (const auto& evaluation : sample.evaluations) {
        if (evaluation.action == action) {
            return &evaluation;
        }
    }
    return nullptr;
}

} // namespace

std::string_view candidate_source_name(CandidateSource source) noexcept {
    switch (source) {
    case CandidateSource::kDeepSearch:
        return "deep_search";
    case CandidateSource::kMcts:
        return "mcts";
    case CandidateSource::kCommittee:
        return "committee";
    case CandidateSource::kRollout:
        return "rollout";
    case CandidateSource::kWorldModel:
        return "world_model";
    case CandidateSource::kReanalysis:
        return "reanalysis";
    case CandidateSource::kReencounter:
        return "reencounter";
    case CandidateSource::kShallowGuess:
        return "shallow_guess";
    }
    return "shallow_guess";
}

void validate_counterfactual_sample(const CounterfactualSample& sample) {
    if (sample.game.empty() || sample.state_ref.empty() || sample.model_version.empty()) {
        throw std::invalid_argument("game・state_ref・model_version は空にできません");
    }
    if (sample.information_set_ref.has_value() && sample.information_set_ref->empty()) {
        throw std::invalid_argument("information_set_ref を書く時は空にできません");
    }
    if (sample.reach_probability.has_value()) {
        require_unit(*sample.reach_probability, "reach_probability");
    }
    if (sample.legal_candidates.empty()) {
        throw std::invalid_argument("合法手が空の学習データは作れません");
    }
    const std::set<std::string> legal(sample.legal_candidates.begin(), sample.legal_candidates.end());
    if (legal.size() != sample.legal_candidates.size()) {
        throw std::invalid_argument("合法手に重複があります");
    }
    if (legal.count(sample.actual_action) == 0) {
        throw std::invalid_argument("実際の手が合法手に含まれていません");
    }
    std::set<std::string> evaluated;
    for (const auto& evaluation : sample.evaluations) {
        if (legal.count(evaluation.action) == 0) {
            throw std::invalid_argument("評価の手が合法手に含まれていません");
        }
        if (!evaluated.insert(evaluation.action).second) {
            throw std::invalid_argument("同じ手の評価が重複しています");
        }
        if (evaluation.value.has_value() && !std::isfinite(*evaluation.value)) {
            throw std::invalid_argument("評価値は有限である必要があります");
        }
        require_unit(evaluation.confidence, "confidence");
        if (evaluation.search_seconds.has_value()) {
            require_non_negative(*evaluation.search_seconds, "search_seconds");
        }
        if (evaluation.search_depth.has_value() && *evaluation.search_depth < 0) {
            throw std::invalid_argument("search_depth は0以上である必要があります");
        }
    }
}

std::vector<CounterfactualTarget> make_regret_targets(const CounterfactualSample& sample) {
    validate_counterfactual_sample(sample);
    const CandidateEvaluation* actual = find_evaluation(sample, sample.actual_action);
    // 実際の手の値が無ければ後悔は定義できない。代用値は作らない。
    if (actual == nullptr || !actual->value.has_value()) {
        return {};
    }
    std::vector<CounterfactualTarget> targets;
    for (const auto& evaluation : sample.evaluations) {
        // 実際に選んだ手は後悔の目標にしない（observed action != correct label）。
        if (evaluation.action == sample.actual_action || !evaluation.value.has_value()) {
            continue;
        }
        CounterfactualTarget target;
        target.action = evaluation.action;
        target.counterfactual_value = *evaluation.value;
        target.instantaneous_regret = std::max(0.0, *evaluation.value - *actual->value);
        // 浅い推測と高品質な再解析を同一視しないため、両方の信頼度の小さい方を使う。
        target.confidence = std::min(evaluation.confidence, actual->confidence);
        target.candidate_provenance =
            std::string(candidate_source_name(evaluation.source)) + ":" + evaluation.provenance;
        target.actual_provenance = std::string(candidate_source_name(actual->source)) + ":" + actual->provenance;
        targets.push_back(target);
    }
    return targets;
}

double reanalysis_priority(const ReanalysisCandidate& candidate) {
    require_non_negative(candidate.max_regret, "max_regret");
    require_unit(candidate.confidence, "confidence");
    return candidate.max_regret * (1.0 - candidate.confidence);
}

std::vector<ReanalysisCandidate> select_reanalysis_queue(std::vector<ReanalysisCandidate> candidates,
                                                         std::size_t capacity) {
    std::vector<std::pair<double, ReanalysisCandidate>> ranked;
    ranked.reserve(candidates.size());
    for (auto& candidate : candidates) {
        ranked.emplace_back(reanalysis_priority(candidate), std::move(candidate));
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& lhs, const auto& rhs) {
        if (lhs.first != rhs.first) {
            return lhs.first > rhs.first;
        }
        return lhs.second.state_ref < rhs.second.state_ref;
    });
    std::vector<ReanalysisCandidate> queue;
    for (std::size_t i = 0; i < ranked.size() && i < capacity; ++i) {
        queue.push_back(std::move(ranked[i].second));
    }
    return queue;
}

CounterfactualSample relabel_sample(const CounterfactualSample& sample, const std::vector<std::string>& actions,
                                    const CandidateEvaluator& evaluator) {
    validate_counterfactual_sample(sample);
    if (!evaluator) {
        throw std::invalid_argument("evaluator が空です");
    }
    std::set<std::string> seen;
    for (const auto& action : actions) {
        if (std::find(sample.legal_candidates.begin(), sample.legal_candidates.end(), action) ==
            sample.legal_candidates.end()) {
            throw std::invalid_argument("再解析する手が合法手にありません: " + action);
        }
        if (!seen.insert(action).second) {
            throw std::invalid_argument("再解析する手が重複しています: " + action);
        }
    }
    CounterfactualSample updated = sample;
    for (const auto& action : actions) {
        const CandidateEvaluation fresh = evaluator(action);
        if (fresh.action != action) {
            throw std::invalid_argument("再解析の結果の手が要求と一致しません: " + action);
        }
        if (fresh.source != CandidateSource::kReanalysis) {
            throw std::invalid_argument("再解析の結果の出どころは kReanalysis である必要があります: " + action);
        }
        if (fresh.value && !std::isfinite(*fresh.value)) {
            throw std::invalid_argument("再解析の評価値は有限である必要があります: " + action);
        }
        require_unit(fresh.confidence, "再解析の信頼度");
        const auto found = std::find_if(updated.evaluations.begin(), updated.evaluations.end(),
                                        [&action](const CandidateEvaluation& e) { return e.action == action; });
        if (found == updated.evaluations.end()) {
            updated.evaluations.push_back(fresh);
            continue;
        }
        // 値が無かった候補に値が入る場合、または信頼度が高くなる場合だけ置き換える（浅い評価で再解析の結果を消さない）。
        const bool gains_value = !found->value && fresh.value;
        const bool more_confident = fresh.value && fresh.confidence > found->confidence;
        if (gains_value || more_confident) {
            *found = fresh;
        }
    }
    validate_counterfactual_sample(updated);
    return updated;
}

} // namespace kadoka::tears_golem
