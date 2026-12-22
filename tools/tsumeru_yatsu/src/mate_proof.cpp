#include "kadoka/tsumeru/mate_proof.hpp"

#include <algorithm>
#include <limits>

namespace kadoka::tsumeru {

// {
//   責務: [first_unknown_reason: 子の中で最初の Unknown の理由を返す],
//   処理: [1: Unknown の子の stop を順に見て、None 以外を返す, 2: 見つからなければ DepthLimit を返す],
//   引数: [children: 子節点の証明結果],
//   戻り値: [StopReason: Unknown の理由（空の理由は作らない）]
// }
static StopReason first_unknown_reason(const std::vector<MateProof>& children) {
    for (const MateProof& child : children) {
        if (child.status == ProofStatus::Unknown && child.stop != StopReason::None)
            return child.stop;
    }
    return StopReason::DepthLimit;
}

// {
//   責務: [attacker_node: 攻め側の手番（OR節点）の証明を、候補手ごとの受け側の証明から合成する],
//   処理: [
//     1: 候補手がなければ NoCandidate の Disproven を返す,
//     2: 証明済みの子があれば、最短の手数に1手を加えて Proven を返す,
//     3: 全子が Disproven なら Disproven を返す,
//     4: それ以外は Unknown と最初の理由を返す
//   ],
//   引数: [children: 候補手ごとの受け側節点の証明結果],
//   戻り値: [合成された MateProof（nodes は子の合計）]
// }
MateProof attacker_node(const std::vector<MateProof>& children) {
    MateProof result;
    if (children.empty()) {
        result.status = ProofStatus::Disproven;
        result.stop = StopReason::NoCandidate;
        return result;
    }

    bool has_proven = false;
    bool all_disproven = true;
    int best_length = std::numeric_limits<int>::max();
    for (const MateProof& child : children) {
        result.nodes += child.nodes;
        if (child.status == ProofStatus::Proven) {
            has_proven = true;
            best_length = std::min(best_length, child.mate_length);
        }
        if (child.status != ProofStatus::Disproven)
            all_disproven = false;
    }

    if (has_proven) {
        result.status = ProofStatus::Proven;
        result.mate_length = best_length + 1;
        result.stop = StopReason::None;
    } else if (all_disproven) {
        result.status = ProofStatus::Disproven;
        result.stop = StopReason::None;
    } else {
        result.status = ProofStatus::Unknown;
        result.stop = first_unknown_reason(children);
    }
    return result;
}

// {
//   責務: [defender_node: 受け側の手番（AND節点）の証明を、全合法応手の攻め側の証明から合成する],
//   処理: [
//     1: いずれかの応手が Disproven なら Disproven を返す,
//     2: complete が false なら IncompleteReplies の Unknown を返す,
//     3: 応手が0件なら、詰まされた局面として Proven・手数0を返す,
//     4: 全応手が Proven なら、最長の手数に1手を加えて Proven を返す,
//     5: それ以外は Unknown と最初の理由を返す
//   ],
//   引数: [children: 全合法応手ごとの攻め側節点の証明結果], [complete: 全合法応手が列挙されていれば true],
//   戻り値: [合成された MateProof（nodes は子の合計）]
// }
MateProof defender_node(const std::vector<MateProof>& children, bool complete) {
    MateProof result;
    bool all_proven = true;
    int longest = 0;
    for (const MateProof& child : children) {
        result.nodes += child.nodes;
        if (child.status == ProofStatus::Disproven) {
            result.status = ProofStatus::Disproven;
            result.stop = StopReason::None;
            return result;
        }
        if (child.status == ProofStatus::Proven) {
            longest = std::max(longest, child.mate_length);
        } else {
            all_proven = false;
        }
    }

    if (!complete) {
        result.status = ProofStatus::Unknown;
        result.stop = StopReason::IncompleteReplies;
        return result;
    }
    if (children.empty()) {
        result.status = ProofStatus::Proven;
        result.mate_length = 0;
        result.stop = StopReason::None;
        return result;
    }
    if (all_proven) {
        result.status = ProofStatus::Proven;
        result.mate_length = longest + 1;
        result.stop = StopReason::None;
        return result;
    }
    result.status = ProofStatus::Unknown;
    result.stop = first_unknown_reason(children);
    return result;
}

// {
//   責務: [budget_stop: ノード数と深さが予算内かを判定し、超過の理由を返す],
//   処理: [
//     1: nodes が max_nodes を超えていれば NodeBudget を返す,
//     2: depth が max_depth を超えていれば DepthLimit を返す,
//     3: いずれも超えなければ None を返す
//   ],
//   引数: [nodes: 現在のノード数], [depth: 現在の深さ（手数）], [budget: 予算],
//   戻り値: [StopReason: 予算内なら None]
// }
StopReason budget_stop(std::uint64_t nodes, int depth, const SearchBudget& budget) {
    if (nodes > budget.max_nodes)
        return StopReason::NodeBudget;
    if (depth > budget.max_depth)
        return StopReason::DepthLimit;
    return StopReason::None;
}

} // namespace kadoka::tsumeru
