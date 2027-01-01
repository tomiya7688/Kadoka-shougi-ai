#include "kadoka/beam/beam_search.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace kadoka::beam {

namespace {

// {
//   責務: [TreeNode: 根手の部分木の1節の評価と木の繋がりを保持する],
//   フィールド: [handle: 節の識別子] [depth: 根の手を1とした深さ] [parent: 親の添字（根の子は -1）] [probe: 節の評価]
//   [kept: 枝刈りされずに残ったか] [kept_children: 残った子の添字] [pruned: 枝刈りされた子の数]
// }
struct TreeNode {
    NodeHandle handle = kRootHandle;
    int depth = 0;
    long parent = -1;
    BeamProbe probe{};
    bool kept = false;
    std::vector<std::size_t> kept_children{};
    std::size_t pruned = 0;
};

// {
//   責務: [Budget: 探索全体の評価回数と停止理由を保持する],
//   フィールド: [limit: 評価回数の上限] [nodes: 使った評価回数] [should_stop: 停止の確認関数（空なら確認しない）] [reason: 止まった理由（完了なら Completed）]
// }
struct Budget {
    std::uint64_t limit = 0;
    std::uint64_t nodes = 0;
    const StopCheck* should_stop = nullptr;
    BeamStopReason reason = BeamStopReason::Completed;
};

// {
//   責務: [may_continue: 次の評価や展開の前に、止めるべきかを確かめる],
//   引数: [budget: 探索全体の予算],
//   戻り値: [続けてよければ true。止めるなら budget.reason を記録して false],
//   副作用: [止める時は budget.reason を書き換える],
//   エラー: [なし]
// }
bool may_continue(Budget& budget) {
    if (budget.reason != BeamStopReason::Completed) {
        return false;
    }
    if (budget.nodes >= budget.limit) {
        budget.reason = BeamStopReason::NodeLimit;
        return false;
    }
    if (budget.should_stop != nullptr && (*budget.should_stop)()) {
        budget.reason = BeamStopReason::Cancelled;
        return false;
    }
    return true;
}

// {
//   責務: [RootOutcome: 1つの根手の部分木を評価した結果を保持する],
//   フィールド: [complete: 途中で止まらずに終わったか] [value: 根の手番側の値] [unexpanded: 枝刈りされた子の数] [approx: 枝刈りが起きたか]
// }
struct RootOutcome {
    bool complete = false;
    int value = 0;
    std::size_t unexpanded = 0;
    bool approx = false;
};

// {
//   責務: [evaluate_root: 1つの根手の部分木を段ごとのBeam Searchで評価し、葉から negamax で値を戻す],
//   処理: [1: 根の子を評価する] [2: 各段で frontier の子を全て列挙して評価する] [3: 手番側の評価が上位 width の子だけを残す]
//   [4: 残った非終局の子で max_depth 未満のものを次の frontier にする] [5: 止まったら完了扱いにしない] [6: 完了したら葉から値を戻す],
//   引数: [game: 子の列挙と評価] [config: 幅・深さ] [budget: 探索全体の予算] [root_child: 根手の節]
//   戻り値: [outcome: 部分木の評価結果],
//   副作用: [budget.nodes と budget.reason を更新する]
//   エラー: [なし]
// }
RootOutcome evaluate_root(BeamGame& game, const BeamConfig& config, Budget& budget, NodeHandle root_child) {
    RootOutcome outcome;
    std::vector<TreeNode> tree;
    if (!may_continue(budget)) {
        return outcome;
    }
    const BeamProbe first = game.probe(root_child, 1);
    ++budget.nodes;
    tree.push_back(TreeNode{root_child, 1, -1, first, true, {}, 0});

    std::vector<std::size_t> frontier;
    if (!first.terminal && config.max_depth > 1) {
        frontier.push_back(0);
    }
    for (int depth = 1; !frontier.empty(); ++depth) {
        // この段で生成した子（tree の添字）を列挙順に集める
        std::vector<std::size_t> generated;
        for (const std::size_t parent : frontier) {
            if (!may_continue(budget)) {
                return outcome;
            }
            const std::vector<NodeHandle> kids = game.children(tree[parent].handle);
            for (const NodeHandle kid : kids) {
                if (!may_continue(budget)) {
                    return outcome;
                }
                const BeamProbe kid_probe = game.probe(kid, depth + 1);
                ++budget.nodes;
                tree.push_back(TreeNode{kid, depth + 1, static_cast<long>(parent), kid_probe, false, {}, 0});
                generated.push_back(tree.size() - 1);
            }
        }

        // 親の手番側から見た値（子の評価の符号反転）が大きい順に、同点は生成順で並べ替える
        std::stable_sort(generated.begin(), generated.end(), [&tree](std::size_t lhs, std::size_t rhs) {
            return -tree[lhs].probe.score > -tree[rhs].probe.score;
        });
        const std::size_t keep = std::min(config.width, generated.size());
        for (std::size_t i = 0; i < generated.size(); ++i) {
            const std::size_t index = generated[i];
            const auto parent = static_cast<std::size_t>(tree[index].parent);
            if (i < keep) {
                tree[index].kept = true;
                tree[parent].kept_children.push_back(index);
            } else {
                ++tree[parent].pruned;
                ++outcome.unexpanded;
            }
        }

        // 残った非終局の子のうち、深さの上限に達していないものを次の frontier にする
        frontier.clear();
        for (std::size_t i = 0; i < keep; ++i) {
            const std::size_t index = generated[i];
            if (!tree[index].probe.terminal && tree[index].depth < config.max_depth) {
                frontier.push_back(index);
            }
        }
    }

    // 葉から根へ値を戻す。枝刈りされた子は使わず、残った子が無い節は静的評価を値にする
    std::vector<int> value(tree.size(), 0);
    for (std::size_t i = tree.size(); i-- > 0;) {
        const TreeNode& node = tree[i];
        if (node.probe.terminal || node.kept_children.empty()) {
            value[i] = node.probe.score;
        } else {
            int best = std::numeric_limits<int>::min();
            for (const std::size_t child : node.kept_children) {
                best = std::max(best, -value[child]);
            }
            value[i] = best;
        }
    }
    outcome.complete = true;
    outcome.value = -value[0];
    outcome.approx = outcome.unexpanded > 0;
    return outcome;
}

} // namespace

// {
//   責務: [run_beam_search: 根手ごとに段ごとの Beam Search を行い、完了した根手の中で値が最大の手を返す],
//   処理: [1: 幅と深さを確かめる] [2: 根の子を列挙する] [3: 根手を順に評価し、止まったら残りの根手は記録だけ残す] [4: 完了した根手の最大を選ぶ],
//   引数: [game: 子の列挙と評価] [config: 幅・深さ・評価回数の上限] [should_stop: 停止の確認関数],
//   戻り値: [result: 最良の根手・根手ごとの記録・停止理由],
//   副作用: [game の内部状態が増える],
//   エラー: [width が0、または max_depth が1未満なら std::invalid_argument]
// }
BeamResult run_beam_search(BeamGame& game, const BeamConfig& config, const StopCheck& should_stop) {
    if (config.width == 0) {
        throw std::invalid_argument("beam width must be at least 1");
    }
    if (config.max_depth < 1) {
        throw std::invalid_argument("beam max_depth must be at least 1");
    }

    BeamResult result;
    const std::vector<NodeHandle> roots = game.children(kRootHandle);
    if (roots.empty()) {
        result.stop = BeamStopReason::NoMoves;
        return result;
    }

    Budget budget;
    budget.limit = config.node_limit;
    budget.should_stop = should_stop ? &should_stop : nullptr;

    for (std::size_t index = 0; index < roots.size(); ++index) {
        BeamRootReport report;
        report.handle = roots[index];
        if (budget.reason != BeamStopReason::Completed) {
            // 止まった後の根手は評価しない。記録だけ残す
            result.roots.push_back(report);
            continue;
        }
        const std::uint64_t before = budget.nodes;
        const RootOutcome outcome = evaluate_root(game, config, budget, roots[index]);
        report.nodes = budget.nodes - before;
        report.complete = outcome.complete;
        if (outcome.complete) {
            report.value = outcome.value;
            report.unexpanded = outcome.unexpanded;
            report.approx = outcome.approx;
            if (!result.best_index || outcome.value > result.best_score) {
                result.best_index = index;
                result.best_score = outcome.value;
            }
        }
        result.roots.push_back(report);
    }
    result.nodes = budget.nodes;
    result.stop = budget.reason;
    return result;
}

// {
//   責務: [reference_negamax: 全幅の固定深さ negamax を参照値として返す（枝刈りなし）],
//   処理: [1: 終局なら終局の値] [2: 残りの深さが0、または子が無ければ静的評価] [3: 子の -値 の最大],
//   引数: [game: 子の列挙と評価] [node: 評価する節] [ply: 根からの手数] [remaining: 残りの深さ],
//   戻り値: [value: 節の手番側の視点の値],
//   副作用: [game の内部状態が増える],
//   エラー: [なし]
// }
int reference_negamax(BeamGame& game, NodeHandle node, int ply, int remaining) {
    const BeamProbe probe = game.probe(node, ply);
    if (probe.terminal || remaining <= 0) {
        return probe.score;
    }
    const std::vector<NodeHandle> kids = game.children(node);
    if (kids.empty()) {
        return probe.score;
    }
    int best = std::numeric_limits<int>::min();
    for (const NodeHandle kid : kids) {
        best = std::max(best, -reference_negamax(game, kid, ply + 1, remaining - 1));
    }
    return best;
}

} // namespace kadoka::beam
