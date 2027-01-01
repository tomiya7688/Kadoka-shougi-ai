#include "kadoka/exploration/novelty_archive.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::exploration {
namespace {

/* {
  "責務": {
    "is_finite_behavior": "挙動の全次元が有限な値で、次元が1以上かを判定する"
  },
  "処理": [
    "次元数が0なら不正とする",
    "各値が有限かを確認する"
  ],
  "引数": {
    "behavior": "判定する挙動"
  },
  "戻り値": {
    "ok": "有効ならtrue"
  }
} */
bool is_finite_behavior(const BehaviorDescriptor& behavior) {
    if (behavior.values.empty())
        return false;
    return std::all_of(behavior.values.begin(), behavior.values.end(),
                       [](double value) { return std::isfinite(value); });
}

/* {
  "責務": {
    "require_behavior": "挙動の有効性と期待する次元数を検証する"
  },
  "処理": [
    "有限性と次元数が一致するかを確認する"
  ],
  "引数": {
    "behavior": "検証する挙動",
    "dimension": "期待する次元数",
    "name": "エラー文に使う名前"
  },
  "戻り値": [],
  "エラー": {
    "invalid_argument": "無効な挙動"
  }
} */
void require_behavior(const BehaviorDescriptor& behavior, std::size_t dimension, const char* name) {
    if (!is_finite_behavior(behavior))
        throw std::invalid_argument(std::string(name) + "の挙動が空または有限でありません");
    if (behavior.values.size() != dimension)
        throw std::invalid_argument(std::string(name) + "の次元数が他の個体と一致しません");
}

/* {
  "責務": {
    "euclidean_distance": "同じ次元の2つの挙動の距離を求める"
  },
  "処理": [
    "各次元の差の二乗和を求める",
    "平方根を返す"
  ],
  "引数": {
    "lhs": "比較元",
    "rhs": "比較先。次元数はlhsと同じであること"
  },
  "戻り値": {
    "distance": "ユークリッド距離"
  }
} */
double euclidean_distance(const BehaviorDescriptor& lhs, const BehaviorDescriptor& rhs) {
    double sum = 0.0;
    for (std::size_t i = 0; i < lhs.values.size(); ++i) {
        const double diff = lhs.values[i] - rhs.values[i];
        sum += diff * diff;
    }
    return std::sqrt(sum);
}

/* {
  "責務": {
    "clamp_threshold": "閾値を設定の下限と上限の範囲へ収める"
  },
  "処理": [
    "min_thresholdとmax_thresholdの範囲へ丸める"
  ],
  "引数": {
    "threshold": "収める閾値",
    "policy": "下限と上限を持つ設定"
  },
  "戻り値": {
    "threshold": "範囲内の閾値"
  }
} */
double clamp_threshold(const double threshold, const NoveltyPolicy& policy) {
    return std::clamp(threshold, policy.min_threshold, policy.max_threshold);
}

/* {
  "責務": {
    "validate_policy": "設定値が仕様の範囲内かを検証する"
  },
  "処理": [
    "近傍数と容量が1以上かを確認する",
    "閾値と範囲が有限で min_threshold <= admission_threshold <= max_threshold かを確認する",
    "目標採用率が0以上1以下、調整量が0以上の有限値かを確認する"
  ],
  "引数": {
    "policy": "検証する設定"
  },
  "戻り値": [],
  "エラー": {
    "invalid_argument": "範囲外の値"
  }
} */
void validate_policy(const NoveltyPolicy& policy) {
    if (policy.neighbor_count == 0)
        throw std::invalid_argument("neighbor_countは1以上にしてください");
    if (policy.capacity == 0)
        throw std::invalid_argument("capacityは1以上にしてください");
    const bool thresholds_finite = std::isfinite(policy.min_threshold) && std::isfinite(policy.max_threshold) &&
                                   std::isfinite(policy.admission_threshold);
    if (!thresholds_finite || policy.min_threshold > policy.max_threshold ||
        policy.admission_threshold < policy.min_threshold || policy.admission_threshold > policy.max_threshold)
        throw std::invalid_argument("閾値は有限で、min_threshold以上max_threshold以下にしてください");
    if (!std::isfinite(policy.target_admission_rate) || policy.target_admission_rate < 0.0 ||
        policy.target_admission_rate > 1.0)
        throw std::invalid_argument("target_admission_rateは0以上1以下にしてください");
    if (!std::isfinite(policy.adjustment_step) || policy.adjustment_step < 0.0)
        throw std::invalid_argument("adjustment_stepは0以上の有限値にしてください");
}

} /* namespace */

double novelty_score(const BehaviorDescriptor& candidate, std::span<const BehaviorDescriptor> reference,
                     const std::size_t neighbor_count) {
    if (neighbor_count == 0)
        throw std::invalid_argument("neighbor_countは1以上にしてください");
    if (!is_finite_behavior(candidate))
        throw std::invalid_argument("候補の挙動が空または有限でありません");
    if (reference.empty())
        return 0.0;

    /* 参照個体との距離を求める。次元数が違う参照は比較できないので拒否する */
    std::vector<double> distances;
    distances.reserve(reference.size());
    for (const BehaviorDescriptor& other : reference) {
        require_behavior(other, candidate.values.size(), "参照");
        distances.push_back(euclidean_distance(candidate, other));
    }

    /* 近い順に neighbor_count 件（足りなければ全件）を選び、平均を取る */
    const std::size_t k = std::min(neighbor_count, distances.size());
    std::nth_element(distances.begin(), distances.begin() + static_cast<std::ptrdiff_t>(k - 1), distances.end());
    double sum = 0.0;
    for (std::size_t i = 0; i < k; ++i)
        sum += distances[i];
    return sum / static_cast<double>(k);
}

double adjusted_threshold(const NoveltyPolicy& policy, const std::size_t offered, const std::size_t admitted) {
    validate_policy(policy);
    if (admitted > offered)
        throw std::invalid_argument("採用数は提示数以下にしてください");

    /* 提示が無い場合は採用率が分からないので、閾値を変えない */
    if (offered == 0)
        return clamp_threshold(policy.admission_threshold, policy);

    const double rate = static_cast<double>(admitted) / static_cast<double>(offered);
    const double next = policy.admission_threshold + policy.adjustment_step * (rate - policy.target_admission_rate);
    return clamp_threshold(next, policy);
}

NoveltyArchive::NoveltyArchive(NoveltyPolicy policy) : policy_(std::move(policy)) {
    validate_policy(policy_);
}

AdmissionDecision NoveltyArchive::offer(const NoveltyCandidate& candidate,
                                        std::span<const BehaviorDescriptor> population) {
    if (candidate.id.empty())
        throw std::invalid_argument("候補IDが空です");
    if (!std::isfinite(candidate.win_rate) || candidate.win_rate < 0.0 || candidate.win_rate > 1.0)
        throw std::invalid_argument("win_rateは0以上1以下にしてください");
    for (const NoveltyEntry& entry : entries_) {
        if (entry.candidate_id == candidate.id)
            throw std::invalid_argument("保存済みの個体IDと重複しています");
    }
    if (!is_finite_behavior(candidate.behavior))
        throw std::invalid_argument("候補の挙動が空または有限でありません");

    /* 保存済み個体と同じ世代の個体を参照にする。次元数はこの時点で揃えておく */
    const std::size_t dimension = candidate.behavior.values.size();
    std::vector<BehaviorDescriptor> reference;
    reference.reserve(entries_.size() + population.size());
    for (const NoveltyEntry& entry : entries_) {
        require_behavior(entry.behavior, dimension, "保存済み");
        reference.push_back(entry.behavior);
    }
    for (const BehaviorDescriptor& other : population) {
        require_behavior(other, dimension, "集団");
        reference.push_back(other);
    }

    AdmissionDecision decision;
    decision.novelty = novelty_score(candidate.behavior, reference, policy_.neighbor_count);
    ++offered_since_tune_;

    /* 空のアーカイブは既知の挙動が無いので、初回の個体を保存する。以後は閾値で判定する */
    const bool first = entries_.empty();
    decision.admitted = first || decision.novelty >= policy_.admission_threshold;
    if (!decision.admitted) {
        return decision;
    }

    NoveltyEntry stored;
    stored.candidate_id = candidate.id;
    stored.behavior = candidate.behavior;
    stored.novelty = decision.novelty;
    stored.win_rate = candidate.win_rate;

    /* 容量に余裕があれば追加する。上限なら最も新規性の低い個体より高い場合だけ差し替える */
    if (entries_.size() < policy_.capacity) {
        entries_.push_back(std::move(stored));
    } else {
        auto weakest =
            std::min_element(entries_.begin(), entries_.end(), [](const NoveltyEntry& lhs, const NoveltyEntry& rhs) {
                return lhs.novelty < rhs.novelty;
            });
        if (decision.novelty > weakest->novelty) {
            decision.replaced_id = weakest->candidate_id;
            *weakest = std::move(stored);
        } else {
            decision.admitted = false;
            return decision;
        }
    }
    ++admitted_since_tune_;
    return decision;
}

void NoveltyArchive::tune_threshold() {
    policy_.admission_threshold = adjusted_threshold(policy_, offered_since_tune_, admitted_since_tune_);
    offered_since_tune_ = 0;
    admitted_since_tune_ = 0;
}

const std::vector<NoveltyEntry>& NoveltyArchive::entries() const noexcept {
    return entries_;
}

const NoveltyPolicy& NoveltyArchive::policy() const noexcept {
    return policy_;
}

/* {
  "責務": {
    "allows_direct_teacher_label": "保存個体を教師ラベルへ直接使ってよいかを判定する"
  },
  "処理": [
    "exploration_only が true なら許可しない",
    "false の場合だけ許可する"
  ],
  "引数": {
    "entry": "判定する保存個体"
  },
  "戻り値": {
    "allowed": "直接の教師ラベル利用を許すならtrue"
  }
} */
bool allows_direct_teacher_label(const NoveltyEntry& entry) {
    // 探索元に限定された個体は、強AIによる再評価を経ても教師ラベルへ直接使わない
    return !entry.exploration_only;
}

} /* namespace kadoka::exploration */
