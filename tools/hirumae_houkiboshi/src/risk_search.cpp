#include "kadoka/hirumae/risk_search.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>

namespace kadoka::hirumae {

namespace {

// {
//   責務: [TreeNode: 探索の 1 局面の結果（根の視点の点数・分布・証明結果）],
//   フィールド: [score: 根の視点の点数] [probs: 根の視点の支持点の確率] [proven: 証明結果]
// }
struct TreeNode {
    double score;
    std::array<double, kSupportSize> probs;
    ProvenResult proven;
};

// {
//   責務: [leaf_score: 葉の点数を求める（証明済みの勝ちは +∞、負けは -∞、それ以外は方針の点数）],
//   処理: [1: 証明済みの勝ち・負けを判定する] [2: それ以外は危険度指標を求めて方針の点数にする],
//   引数: [proven: 葉の証明結果] [probs: 葉の根の視点の支持点の確率] [policy: 方針],
//   戻り値: [score: 点数],
//   副作用: [なし],
//   エラー: [なし]
// }
double leaf_score(const ProvenResult proven, const std::array<double, kSupportSize>& probs, const RiskPolicy& policy) {
    if (proven == ProvenResult::Win) {
        return std::numeric_limits<double>::infinity();
    }
    if (proven == ProvenResult::Loss) {
        return -std::numeric_limits<double>::infinity();
    }
    return score_metrics(compute_metrics(probs), policy);
}

// {
//   責務: [one_hot: 指定の支持点に確率 1 を置いた分布を作る（証明済みの勝ち・負けの分布）],
//   引数: [index: 支持点の位置],
//   戻り値: [probs: 分布],
//   副作用: [なし],
//   エラー: [なし]
// }
std::array<double, kSupportSize> one_hot(const std::size_t index) {
    std::array<double, kSupportSize> probs{};
    probs[index] = 1.0;
    return probs;
}

// {
//   責務: [search_tree_node: 局面の値を、根の視点の点数・分布・証明結果で再帰的に求める（αβ の打ち切り付き）],
//   処理: [1: 手番に合法手が無ければ詰みとして証明する] [2: 残りの手数が 0 なら葉の分布を予測し、手番が相手なら根の視点へ反転する] [3: 根の手番は点数最大、相手の手番は点数最小を選ぶ] [4: α と β が交わったら残りを打ち切る],
//   引数: [position: 局面] [remaining: 残りの手数] [root_to_move: 手番が根の側か] [model: 分布 Value] [policy: 葉の点数に使う方針] [alpha: 根の側が確保した下限] [beta: 相手が確保した上限] [counts: 探索の数を書く先],
//   戻り値: [node: 点数・分布・証明結果],
//   副作用: [counts に葉と打ち切りの数を足す],
//   エラー: [なし]
// }
TreeNode search_tree_node(const shogi::Position& position, const int remaining, const bool root_to_move,
                          const DistValueModel& model, const RiskPolicy& policy, double alpha, double beta,
                          SearchStats& counts) {
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        // 手番の側に合法手が無ければ詰み。根の手番なら根の負け、相手の手番なら根の勝ち。
        if (root_to_move) {
            return TreeNode{-std::numeric_limits<double>::infinity(), one_hot(0), ProvenResult::Loss};
        }
        return TreeNode{std::numeric_limits<double>::infinity(), one_hot(kSupportSize - 1), ProvenResult::Win};
    }
    if (remaining == 0) {
        ++counts.leaves;
        auto probs = model.predict_probs(position);
        // 葉の手番が相手なら、分布は相手の視点なので根の視点へ反転する（支持点の並びを逆にする）。
        if (!root_to_move) {
            std::reverse(probs.begin(), probs.end());
        }
        return TreeNode{leaf_score(ProvenResult::None, probs, policy), probs, ProvenResult::None};
    }
    TreeNode best{root_to_move ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity(),
                  one_hot(kSupportSize / 2), ProvenResult::None};
    bool first = true;
    for (const auto move : moves) {
        const auto child = position.after_move(move);
        const TreeNode node = search_tree_node(child, remaining - 1, !root_to_move, model, policy, alpha, beta, counts);
        const bool better = root_to_move ? node.score > best.score : node.score < best.score;
        if (first || better) {
            best = node;
            first = false;
        }
        if (root_to_move) {
            alpha = std::max(alpha, best.score);
        } else {
            beta = std::min(beta, best.score);
        }
        if (alpha >= beta) {
            ++counts.cutoffs;
            break;
        }
    }
    return best;
}

} // namespace

// {
//   責務: [search_depth2 の実体。根の手ごとに相手の応手の最小を取り、根の最良点と比べて打ち切る],
//   処理: [1: 根の合法手を並べ、上限まで順に調べる] [2: 相手の応手ごとに葉を作る] [3: 相手の最小の点数と、その葉を覚える] [4: 根の最良点以下になったら打ち切る],
//   引数: [同 search_depth2],
//   戻り値: [同 search_depth2],
//   副作用: [stats に数を足す],
//   エラー: [同 search_depth2]
// }
std::vector<Candidate> search_depth2(const shogi::Position& root, const DistValueModel& model,
                                     const std::string& policy_name, const std::size_t root_limit,
                                     SearchStats* stats) {
    const RiskPolicy policy = get_policy(policy_name);
    SearchStats local{};
    SearchStats& counts = stats != nullptr ? *stats : local;

    const auto root_moves = shogi::generate_legal_moves(root);
    const std::size_t count = std::min(root_limit, root_moves.size());
    std::vector<Candidate> candidates;
    candidates.reserve(count);

    // 根の最良点（これ以下の手は選ばれないので、相手の応手の探索を打ち切れる）。
    double alpha = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < count; ++i) {
        Candidate candidate;
        candidate.move = root_moves[i];
        const auto child = root.after_move(root_moves[i]);
        const auto replies = shogi::generate_legal_moves(child);
        if (replies.empty()) {
            // 相手に合法手が無ければ、この手で勝ち（玉を詰ませた手）。
            candidate.proven = ProvenResult::Win;
            candidate.probs = one_hot(kSupportSize - 1);
            candidates.push_back(candidate);
            alpha = std::numeric_limits<double>::infinity();
            continue;
        }

        // 相手は点数が最も低い応手を選ぶ（危険度を伝播させる）。
        double minimum = std::numeric_limits<double>::infinity();
        std::array<double, kSupportSize> leaf_probs = one_hot(kSupportSize / 2);
        ProvenResult leaf_proven = ProvenResult::None;
        for (std::size_t r = 0; r < replies.size(); ++r) {
            const auto grandchild = child.after_move(replies[r]);
            ++counts.leaves;
            std::array<double, kSupportSize> probs{};
            ProvenResult proven = ProvenResult::None;
            if (shogi::generate_legal_moves(grandchild).empty()) {
                // 応手の後に根の側へ合法手が無ければ、根は負け（詰まされた）。
                proven = ProvenResult::Loss;
                probs = one_hot(0);
            } else {
                // 葉は根の手番なので、予測の分布はそのまま根の視点になる。
                probs = model.predict_probs(grandchild);
            }
            const double score = leaf_score(proven, probs, policy);
            if (score < minimum || r == 0) {
                minimum = score;
                leaf_probs = probs;
                leaf_proven = proven;
            }
            // 既存の最良点以下なら、この手は選ばれないので残りの応手は調べない（αβ の打ち切り）。
            if (minimum <= alpha) {
                ++counts.cutoffs;
                break;
            }
        }
        candidate.probs = leaf_probs;
        candidate.proven = leaf_proven;
        alpha = std::max(alpha, minimum);
        candidates.push_back(candidate);
    }
    return candidates;
}


// {
//   責務: [search_depth3 の実体。根の手ごとに、相手・根・葉（相手の手番）の 3 手先を search_tree_node で求める],
//   処理: [1: 根の合法手を並べ、上限まで調べる] [2: 根の手の後の局面を、相手の手番・残り 2 手で評価する] [3: 既存の最良点以下になった手は、その時点の値を候補にする],
//   引数: [同 search_depth3],
//   戻り値: [同 search_depth3],
//   副作用: [stats に数を足す],
//   エラー: [同 search_depth3]
// }
std::vector<Candidate> search_depth3(const shogi::Position& root, const DistValueModel& model,
                                     const std::string& policy_name, const std::size_t root_limit,
                                     SearchStats* stats) {
    const RiskPolicy policy = get_policy(policy_name);
    SearchStats local{};
    SearchStats& counts = stats != nullptr ? *stats : local;
    const auto root_moves = shogi::generate_legal_moves(root);
    const std::size_t count = std::min(root_limit, root_moves.size());
    std::vector<Candidate> candidates;
    candidates.reserve(count);
    double alpha = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < count; ++i) {
        const auto child = root.after_move(root_moves[i]);
        const TreeNode node = search_tree_node(child, 2, false, model, policy, alpha,
                                               std::numeric_limits<double>::infinity(), counts);
        Candidate candidate;
        candidate.move = root_moves[i];
        candidate.probs = node.probs;
        candidate.proven = node.proven;
        alpha = std::max(alpha, node.score);
        candidates.push_back(candidate);
    }
    return candidates;
}

} // namespace kadoka::hirumae
