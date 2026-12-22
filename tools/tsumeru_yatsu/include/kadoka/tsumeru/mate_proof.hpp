#pragma once

#include <cstdint>
#include <vector>

namespace kadoka::tsumeru {

// {
//   責務: [ProofStatus: 詰み証明の結論を、証明・不詰・不明の3値で区別する],
//   値: [
//     Proven: 攻め側の勝ち（詰み）が証明された,
//     Disproven: 攻め側の勝ちがないことが、探索範囲内で証明された,
//     Unknown: 予算・深さ・未展開などにより結論が出なかった
//   ],
//   補足: [Unknown を Disproven と混同しない。深さ制限内の不詰は Unknown と同じく無制限の不詰ではない]
// }
enum class ProofStatus { Proven, Disproven, Unknown };

// {
//   責務: [StopReason: Unknown になった理由を記録する],
//   値: [
//     None: 理由なし（Proven / Disproven のとき）,
//     NodeBudget: ノード予算を超えた,
//     DepthLimit: 探索深さの上限に達した,
//     IncompleteReplies: 受け側の全合法応手が展開されていない,
//     NoCandidate: 攻め側の候補手が存在しない（Disproven の理由として使う）
//   ]
// }
enum class StopReason { None, NodeBudget, DepthLimit, IncompleteReplies, NoCandidate };

// {
//   責務: [SearchBudget: 詰み証明探索の予算（ノード数・深さ）を保持する],
//   フィールド: [
//     max_nodes: 探索ノードの上限,
//     max_depth: 探索深さ（手数）の上限
//   ],
//   補足: [既定値は TuningConfig が持つ。ここでは値を固定しない]
// }
struct SearchBudget {
    std::uint64_t max_nodes = 0;
    int max_depth = 0;
};

// {
//   責務: [MateProof: 1つの局面に対する詰み証明の結果を、理由つきで保持する],
//   フィールド: [
//     status: 証明の結論,
//     mate_length: Proven のときの詰みまでの手数（手番側の手を含む。Proven 以外は 0）,
//     stop: Unknown の理由（Proven / Disproven では None）,
//     nodes: 証明に使ったノード数
//   ],
//   補足: [証明済みの勝ちを表す型。推定攻撃力（AttackEstimate）とは別の型として扱う]
// }
struct MateProof {
    ProofStatus status = ProofStatus::Unknown;
    int mate_length = 0;
    StopReason stop = StopReason::None;
    std::uint64_t nodes = 0;
};

// {
//   責務: [attacker_node: 攻め側の手番（OR節点）の証明を、候補手ごとの受け側の証明から合成する],
//   処理: [
//     1: 候補手の証明のいずれかが Proven なら、その最短の手数に1手を加えて Proven とする,
//     2: 候補手がなければ NoCandidate つきの Disproven とする,
//     3: 全候補が Disproven なら Disproven とする,
//     4: それ以外は最初に見つかった Unknown の理由を引き継いで Unknown とする
//   ],
//   引数: [children: 候補手ごとの受け側節点の証明結果（順序は問わない）],
//   戻り値: [合成された攻め側節点の MateProof（nodes は子の合計）]
// }
MateProof attacker_node(const std::vector<MateProof>& children);

// {
//   責務: [defender_node: 受け側の手番（AND節点）の証明を、全合法応手の攻め側の証明から合成する],
//   処理: [
//     1: いずれかが Disproven なら Disproven とする（反証された応手は、列挙の完全性に関係なく有効）,
//     2: complete が false なら、全応手が展開されていないため IncompleteReplies つきの Unknown とする,
//     3: 合法応手が0件なら、詰まされた局面として Proven・手数0とする,
//     4: 全応手が Proven なら、その最長の手数に1手を加えて Proven とする,
//     5: それ以外は Unknown とする（子の Unknown の理由を引き継ぐ）
//   ],
//   引数: [children: 全合法応手ごとの攻め側節点の証明結果], [complete: 全合法応手が列挙されていれば true],
//   戻り値: [合成された受け側節点の MateProof（nodes は子の合計）]
// }
MateProof defender_node(const std::vector<MateProof>& children, bool complete);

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
StopReason budget_stop(std::uint64_t nodes, int depth, const SearchBudget& budget);

} // namespace kadoka::tsumeru
