#include "kadoka/opponent_model/opponent_model.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>

namespace kadoka::opponent_model {
namespace {

/* {
  "責務": "設定値が有効な範囲にあるかを検証する",
  "処理": ["各値の有限性と範囲を確認し、外れていれば例外を送出する"],
  "引数": {"config": "検証する設定"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外または非有限なら std::invalid_argument",
  "補足": "prior_strength は0で割らないために正であることを要求する"
} */
void validate_config(const ModelConfig& config) {
    if (!std::isfinite(config.prior_strength) || config.prior_strength <= 0.0) {
        throw std::invalid_argument("prior_strength は正の有限値であること");
    }
    if (!std::isfinite(config.min_confidence) || config.min_confidence < 0.0 || config.min_confidence > 1.0) {
        throw std::invalid_argument("min_confidence は0以上1以下の有限値であること");
    }
    if (!std::isfinite(config.max_robust_drop_cp) || config.max_robust_drop_cp < 0.0) {
        throw std::invalid_argument("max_robust_drop_cp は0以上の有限値であること");
    }
    if (!std::isfinite(config.model_risk_penalty) || config.model_risk_penalty < 0.0) {
        throw std::invalid_argument("model_risk_penalty は0以上の有限値であること");
    }
    if (!std::isfinite(config.min_coverage) || config.min_coverage <= 0.0 || config.min_coverage > 1.0) {
        throw std::invalid_argument("min_coverage は0より大きく1以下の有限値であること");
    }
}

/* {
  "責務": "手や応手の識別子が空でないかを検証する",
  "処理": ["空文字なら例外を送出する"],
  "引数": {"move_id": "検証する識別子"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "空なら std::invalid_argument",
  "補足": "識別子の文字種は制限しない"
} */
void validate_move_id(const std::string& move_id) {
    if (move_id.empty()) {
        throw std::invalid_argument("move_id は空文字を許さない");
    }
}

/* {
  "責務": "評価値が有限であることを検証する",
  "処理": ["NaN と無限大を拒否する"],
  "引数": {"value": "検証する評価値（センチポーン）", "name": "エラー文に出す項目名"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "非有限なら std::invalid_argument",
  "補足": "評価値の大小比較を壊す値を入口で止める"
} */
void validate_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " は有限値であること");
    }
}

} // namespace

ResponseModel::ResponseModel(const std::vector<ResponseProbability>& prior, ModelConfig config) : config_(config) {
    validate_config(config_);
    if (prior.empty()) {
        throw std::invalid_argument("一般priorは1つ以上の応手を持つこと");
    }
    double total = 0.0;
    for (const ResponseProbability& entry : prior) {
        validate_move_id(entry.move_id);
        if (!std::isfinite(entry.probability) || entry.probability < 0.0) {
            throw std::invalid_argument("prior の確率は0以上の有限値であること");
        }
        if (prior_.count(entry.move_id) != 0) {
            throw std::invalid_argument("prior の応手IDが重複している");
        }
        prior_[entry.move_id] = entry.probability;
        total += entry.probability;
    }
    if (total <= 0.0) {
        throw std::invalid_argument("prior の確率の合計は正であること");
    }
    // 合計を1にそろえる。元の比率は変えない。
    for (auto& [move_id, probability] : prior_) {
        probability /= total;
    }
}

void ResponseModel::observe(const ObservedMove& move) {
    validate_move_id(move.move_id);
    if (move.candidate_count == 0) {
        throw std::invalid_argument("candidate_count は1以上であること");
    }
    if (move.think_ms.has_value() && (!std::isfinite(*move.think_ms) || *move.think_ms < 0.0)) {
        throw std::invalid_argument("think_ms は0以上の有限値であること");
    }
    // 観測は応手の回数としてだけ数える。最善手の正解ラベルとしては扱わない。
    counts_[move.move_id] += 1;
    samples_ += 1;
}

std::vector<ResponseProbability> ResponseModel::predict() const {
    const double strength = config_.prior_strength;
    const double denominator = static_cast<double>(samples_) + strength;

    // prior と観測の応手の和集合を、応手ID順に並べる。
    std::set<std::string> move_ids;
    for (const auto& [move_id, probability] : prior_) {
        move_ids.insert(move_id);
    }
    for (const auto& [move_id, count] : counts_) {
        move_ids.insert(move_id);
    }

    std::vector<ResponseProbability> result;
    result.reserve(move_ids.size());
    for (const std::string& move_id : move_ids) {
        const auto prior_it = prior_.find(move_id);
        const double prior = prior_it == prior_.end() ? 0.0 : prior_it->second;
        const auto count_it = counts_.find(move_id);
        const double count = count_it == counts_.end() ? 0.0 : static_cast<double>(count_it->second);
        result.push_back(ResponseProbability{move_id, (count + strength * prior) / denominator});
    }
    return result;
}

double ResponseModel::confidence() const {
    const double observed = static_cast<double>(samples_);
    return observed / (observed + config_.prior_strength);
}

std::size_t ResponseModel::sample_count() const {
    return samples_;
}

const ModelConfig& ResponseModel::config() const {
    return config_;
}

SelectionResult select_safe_exploit(const ResponseModel& model, std::span<const ExploitCandidate> candidates) {
    SelectionResult result;
    result.confidence = model.confidence();
    if (candidates.empty()) {
        result.fallback = FallbackReason::no_candidates;
        return result;
    }

    // 入力の検証。以降は有限な評価値だけを比べる。
    for (const ExploitCandidate& candidate : candidates) {
        validate_move_id(candidate.move_id);
        validate_finite(candidate.robust_value_cp, "robust_value_cp");
        for (const auto& [response_id, value] : candidate.response_values_cp) {
            validate_move_id(response_id);
            validate_finite(value, "response_values_cp");
        }
    }

    // 詰み・強制負けの恐れがある候補は、搾取の対象外として常に除外する。
    std::optional<double> best_robust;
    for (const ExploitCandidate& candidate : candidates) {
        if (candidate.forced_loss_risk) {
            continue;
        }
        if (!best_robust.has_value() || candidate.robust_value_cp > *best_robust) {
            best_robust = candidate.robust_value_cp;
        }
    }
    if (!best_robust.has_value()) {
        result.fallback = FallbackReason::all_excluded;
        result.excluded_count = candidates.size();
        return result;
    }

    // 基準の最良評価から許容帯より悪化した候補を除外する。
    std::vector<std::size_t> eligible;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const ExploitCandidate& candidate = candidates[index];
        if (candidate.forced_loss_risk ||
            candidate.robust_value_cp < *best_robust - model.config().max_robust_drop_cp) {
            result.excluded_count += 1;
            continue;
        }
        eligible.push_back(index);
    }

    // 基準手は許容帯の中で基準評価が最大の候補（同点は入力順の先）。
    std::size_t baseline = eligible.front();
    for (std::size_t index : eligible) {
        if (candidates[index].robust_value_cp > candidates[baseline].robust_value_cp) {
            baseline = index;
        }
    }

    // 信頼度が足りない時は搾取を使わず、基準手へ戻す。
    if (result.confidence < model.config().min_confidence) {
        result.fallback = FallbackReason::low_confidence;
        result.move_id = candidates[baseline].move_id;
        result.selected_index = baseline;
        result.utility_cp = candidates[baseline].robust_value_cp;
        return result;
    }

    const std::vector<ResponseProbability> predicted = model.predict();
    const double confidence = result.confidence;
    const ModelConfig& config = model.config();

    std::size_t chosen = eligible.front();
    double chosen_utility = -std::numeric_limits<double>::infinity();
    double chosen_gain = 0.0;
    double chosen_downside = 0.0;
    for (std::size_t index : eligible) {
        const ExploitCandidate& candidate = candidates[index];
        const double robust = candidate.robust_value_cp;

        // 予測された応手のうち評価がある分だけで期待値を取る。
        double covered = 0.0;
        double weighted = 0.0;
        double worst = std::numeric_limits<double>::infinity();
        for (const ResponseProbability& response : predicted) {
            const auto value_it = candidate.response_values_cp.find(response.move_id);
            if (value_it == candidate.response_values_cp.end()) {
                continue;
            }
            covered += response.probability;
            weighted += response.probability * value_it->second;
            worst = std::min(worst, value_it->second);
        }

        double gain = 0.0;
        double downside = 0.0;
        if (covered > 0.0 && covered >= config.min_coverage) {
            const double expected = weighted / covered;
            gain = expected - robust;
            downside = std::max(0.0, robust - worst);
        }
        const double utility = robust + confidence * gain - config.model_risk_penalty * downside;

        // 効用が大きい候補を選ぶ。同点は基準評価の高い方、さらに入力順の先。
        const bool better_utility = utility > chosen_utility;
        const bool same_utility_better_robust =
            utility == chosen_utility && robust > candidates[chosen].robust_value_cp;
        if (better_utility || same_utility_better_robust) {
            chosen = index;
            chosen_utility = utility;
            chosen_gain = gain;
            chosen_downside = downside;
        }
    }

    result.move_id = candidates[chosen].move_id;
    result.selected_index = chosen;
    result.exploit_applied = chosen != baseline;
    result.utility_cp = chosen_utility;
    result.exploit_gain_cp = chosen_gain;
    result.downside_cp = chosen_downside;
    return result;
}

} // namespace kadoka::opponent_model
