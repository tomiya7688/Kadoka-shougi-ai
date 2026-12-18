#include "kadoka/obake_kadoka/kadoka_episode_memory.hpp"

#include <algorithm>

namespace kadoka::shogi::obake_kadoka {
namespace {

/* {
  "責務": { "clamp_int": "整数を下限と上限の範囲へ丸める" },
  "引数": { "value": "丸める値", "low": "下限", "high": "上限" },
  "戻り値": { "clamped": "範囲内へ丸めた値" }
} */
int clamp_int(int value, int low, int high) {
    return std::max(low, std::min(high, value));
}

} // namespace

void KadokaEpisodeMemory::reset() {
    stats_.clear();
}

void KadokaEpisodeMemory::record_accepted(const KadokaCandidate& candidate) {
    ++stats_[key_of(candidate)].accepts;
}

void KadokaEpisodeMemory::record_rejected(const KadokaCandidate& candidate) {
    ++stats_[key_of(candidate)].rejects;
}

int KadokaEpisodeMemory::preference(const KadokaCandidate& candidate) const {
    const std::optional<KadokaHypothesisStat> stat = find(candidate);
    if (!stat.has_value()) {
        return 0;
    }
    const int accepts = static_cast<int>(stat->accepts);
    const int rejects = static_cast<int>(stat->rejects);
    // 分母に1を足し、経験が少ない時は0へ寄せる。値は必ず -100 より大きく 100 より小さい
    return (accepts - rejects) * 100 / (accepts + rejects + 1);
}

std::optional<KadokaHypothesisStat> KadokaEpisodeMemory::find(const KadokaCandidate& candidate) const {
    const auto found = stats_.find(key_of(candidate));
    if (found == stats_.end()) {
        return std::nullopt;
    }
    return found->second;
}

KadokaHypothesisKey KadokaEpisodeMemory::key_of(const KadokaCandidate& candidate) {
    KadokaHypothesisKey key{};
    key.piece = candidate.piece;
    key.drop = candidate.drop;
    key.file_delta = clamp_int(candidate.file_delta, -2, 2);
    key.forward_delta = clamp_int(candidate.forward_delta, -2, 2);
    // 打つ手は距離を持たないので0にそろえる
    key.distance_bucket = candidate.drop ? 0 : clamp_int(candidate.distance, 0, 3);
    key.capture = candidate.capture;
    key.promote_attempt = candidate.promote_attempt;
    return key;
}

} // namespace kadoka::shogi::obake_kadoka
