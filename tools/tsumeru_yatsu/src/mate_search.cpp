#include "kadoka/tsumeru/mate_search.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace kadoka::tsumeru {

namespace {

// {
//   責務: [SearchContext: 1回の詰み証明探索で共有する予算・訪問数・置換表を保持する],
//   フィールド: [
//     budget: ノード予算と深さ上限,
//     attacker: 攻め側の色（探索開始時の手番）,
//     visited: 入った節点の総数（予算判定に使う）,
//     table: 「局面と残り深さ」から証明済み・不詰の結果を引く置換表
//   ],
//   補足: [Unknown は予算に依存するため置換表に保存しない]
// }
struct SearchContext {
    SearchBudget budget;
    shogi::Color attacker = shogi::Color::Black;
    std::uint64_t visited = 0;
    std::unordered_map<std::string, MateProof> table;
};

// {
//   責務: [unknown_proof: 予算超過などで結論が出なかった節点の結果を作る],
//   引数: [stop: Unknown の理由（None は許さない）]
//   戻り値: [Unknown と理由を持つ MateProof（nodes は 1）]
//   補足: [呼び出し側は理由が None でないことを保証する]
// }
MateProof unknown_proof(const StopReason stop) {
    MateProof proof;
    proof.status = ProofStatus::Unknown;
    proof.stop = stop;
    proof.nodes = 1;
    return proof;
}

// {
//   責務: [prove_node: 手番側の節点1つを、予算と置換表を使って証明する],
//   処理: [
//     1: 置換表に同じ局面・同じ残り深さの証明済み・不詰があれば、それを返す（nodes は 0）,
//     2: 節点を訪問として数え、予算超過なら Unknown を返す,
//     3: 攻め側の節点なら王手候補を作り、各候補の受け側節点を証明して attacker_node で合成する,
//     4: 受け側の節点なら全合法応手を作り、各応手の攻め側節点を証明して defender_node で合成する（反証が出た時点で打ち切る）,
//     5: 結論が Unknown でなければ置換表へ保存する
//   ],
//   引数: [position: 手番側の局面], [depth: 開始局面からの半手数], [context: 探索の共有状態]
//   戻り値: [その節点の MateProof]
// }
MateProof prove_node(const shogi::Position& position, const int depth, SearchContext& context);

// {
//   責務: [prove_child: 指し手を1手進めた子節点を証明する],
//   引数: [position: 親の局面], [move: 親の手番側の指し手], [depth: 親の半手数], [context: 探索の共有状態]
//   戻り値: [子節点の MateProof]
// }
MateProof prove_child(const shogi::Position& position, const shogi::Move& move, const int depth,
                      SearchContext& context) {
    return prove_node(position.after_move(move), depth + 1, context);
}

MateProof prove_node(const shogi::Position& position, const int depth, SearchContext& context) {
    const int remaining = context.budget.max_depth - depth;
    const std::string key = position.to_sfen() + "#" + std::to_string(remaining);
    if (const auto found = context.table.find(key); found != context.table.end()) {
        MateProof cached = found->second;
        cached.nodes = 0;
        return cached;
    }

    context.visited += 1;
    const StopReason stop = budget_stop(context.visited, depth, context.budget);
    if (stop != StopReason::None)
        return unknown_proof(stop);

    const bool attacker_turn = position.side_to_move() == context.attacker;
    MateProof result;
    if (attacker_turn) {
        // 攻め側: 相手玉に王手をかける合法手だけを候補にする。
        const shogi::Color defender = shogi::opposite(context.attacker);
        std::vector<MateProof> children;
        for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
            const shogi::Position after = position.after_move(move);
            if (!shogi::is_in_check(after, defender))
                continue;
            children.push_back(prove_node(after, depth + 1, context));
        }
        result = attacker_node(children);
    } else {
        // 受け側: 全合法応手を列挙し、反証された応手が出た時点で打ち切る（AND 節点）。
        std::vector<MateProof> children;
        const std::vector<shogi::Move> replies = shogi::generate_legal_moves(position);
        for (const shogi::Move& move : replies) {
            children.push_back(prove_child(position, move, depth, context));
            if (children.back().status == ProofStatus::Disproven)
                break;
        }
        result = defender_node(children, /*complete=*/true);
    }

    result.nodes += 1;
    if (result.status != ProofStatus::Unknown)
        context.table.emplace(key, result);
    return result;
}

} // namespace

MateProof prove_mate(const shogi::Position& position, const SearchBudget& budget) {
    if (budget.max_depth < 0)
        throw std::invalid_argument("prove_mate: max_depth must not be negative");

    SearchContext context;
    context.budget = budget;
    context.attacker = position.side_to_move();
    return prove_node(position, 0, context);
}

} // namespace kadoka::tsumeru
