#include "kadoka/finish/finish_evaluator.hpp"

#include <cstddef>

namespace kadoka::finish {

namespace {

/* {
  "責務": "proof_rank: 証明状態の優先度を返す（大きいほど先に選ぶ）",
  "処理": [
    "1: ProvenWin を最も高くする",
    "2: Unknown を次に高くする",
    "3: Disproved は選択の対象外として最も低くする"
  ],
  "引数": {
    "proof": "証明状態"
  },
  "戻り値": "優先度（ProvenWin が 2、Unknown が 1、Disproved が 0）",
  "副作用": "なし",
  "エラー": "なし"
} */
int proof_rank(const ProofState proof) noexcept {
    switch (proof) {
    case ProofState::ProvenWin:
        return 2;
    case ProofState::Unknown:
        return 1;
    case ProofState::Disproved:
        return 0;
    }
    return 0;
}

} /* namespace */

/* {
  "責務": "finish_score: 寄せ特徴量と重みから、同じ証明状態の中で比べる整数の点数を求める",
  "処理": [
    "1: 推定寄せ距離が無ければ unknown_distance_cap を使う",
    "2: 逃走先・有効な受け・推定寄せ距離は減点し、独立した脅威・攻め駒の到達数は加点する",
    "3: 重み付き和を int64 で返す"
  ],
  "引数": {
    "features": "寄せ特徴量",
    "weights": "重み"
  },
  "戻り値": "点数（大きいほど寄せに近い）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::int64_t finish_score(const FinishFeatures& features, const FinishWeights& weights) noexcept {
    const auto distance = static_cast<std::int64_t>(features.estimated_distance.value_or(weights.unknown_distance_cap));
    std::int64_t score = 0;
    score += static_cast<std::int64_t>(features.independent_threat_count) * weights.independent_threat;
    score += static_cast<std::int64_t>(features.attacker_reach_count) * weights.attacker_reach;
    score -= static_cast<std::int64_t>(features.king_escape_count) * weights.king_escape;
    score -= static_cast<std::int64_t>(features.valid_defense_count) * weights.valid_defense;
    score -= distance * weights.distance;
    return score;
}

/* {
  "責務": "select_finish_move: 候補手から寄せに最も近い1手を決定的に選ぶ",
  "処理": [
    "1: Disproved の候補を対象外とする",
    "2: 証明状態の優先度を先に比べ、ProvenWin を Unknown より優先する",
    "3: 同じ優先度の中では finish_score が大きい手を選ぶ",
    "4: 同点は並び順で先の候補を残す"
  ],
  "引数": {
    "candidates": "証明状態と特徴量を付けた候補手（順序は呼び出し側が決める）",
    "weights": "寄せ特徴量の重み"
  },
  "戻り値": "選んだ手。対象になる候補が無ければ nullopt",
  "副作用": "なし",
  "エラー": "なし"
} */
std::optional<Move> select_finish_move(std::span<const FinishCandidate> candidates, const FinishWeights& weights) {
    std::optional<std::size_t> best_index{};
    int best_rank = 0;
    std::int64_t best_score = 0;

    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const FinishCandidate& candidate = candidates[index];
        if (candidate.proof == ProofState::Disproved)
            continue;

        const int rank = proof_rank(candidate.proof);
        const std::int64_t score = finish_score(candidate.features, weights);
        /* 同点は先に並んだ候補を残すため、厳密に上回るときだけ入れ替える。 */
        const bool better = !best_index.has_value() || rank > best_rank || (rank == best_rank && score > best_score);
        if (better) {
            best_index = index;
            best_rank = rank;
            best_score = score;
        }
    }

    if (!best_index.has_value())
        return std::nullopt;
    return candidates[*best_index].move;
}

} /* namespace kadoka::finish */
