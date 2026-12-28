#include "kadoka/proof_number/search.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>

namespace kadoka::proof_number {
namespace {

/* {"責務": "Node: 統計と証明状態を分けて持つ木の節点", "フィールド": {"state": "履歴を含む状態", "move": "親からの着手", "untried": "未展開の合法手", "children": "子の添字", "numbers": "証明数", "w": "先手視点の価値の合計", "n": "訪問回数", "prior": "事前確率", "depth": "根からの手数", "type": "OR/AND", "side": "手番"}} */
struct Node {
    std::string state{};
    std::string move{};
    std::vector<std::string> untried{};
    std::vector<std::size_t> children{};
    ProofNumbers numbers{};
    double w = 0.0;
    std::uint64_t n = 0;
    double prior = 1.0;
    std::uint32_t depth = 0;
    NodeType type = NodeType::Or;
    Side side = Side::First;
};

/* {"責務": "solved: 節点が確定したかを返す", "引数": {"node": "節点"}, "戻り値": {"solved": "証明か反証ならtrue"}} */
bool solved(const Node& node) {
    return node.numbers.pn == 0 || node.numbers.dn == 0;
}

/* {"責務": "from_side: 先手視点の価値を指定の手番視点にする", "引数": {"value": "先手視点の値", "side": "手番"}, "戻り値": {"value": "手番視点の値"}} */
double from_side(const double value, const Side side) {
    return side == Side::First ? value : 1.0 - value;
}

/* {"責務": "Tree: 1回の探索の木と乱数を保持する", "フィールド": {"game": "ゲーム", "spec": "命題", "config": "設定", "rng": "乱数", "nodes": "節点の配列"}} */
struct Tree {
    const ProofGame& game;
    const PropositionSpec& spec;
    const SearchConfig& config;
    std::mt19937 rng;
    std::vector<Node> nodes{};

    /* {"責務": "add: 節点を作り、末端は確定、他は未展開数から初期証明数を求める", "引数": {"state": "状態", "move": "着手", "depth": "手数", "prior": "事前確率"}, "戻り値": {"index": "節点の添字"}, "副作用": "nodesへ追加する", "エラー": {"std::logic_error": "合法手が無い非末端"}} */
    std::size_t add(std::string state, std::string move, const std::uint32_t depth, const double prior) {
        Node node;
        node.state = std::move(state);
        node.move = std::move(move);
        node.depth = depth;
        node.prior = prior;
        node.side = game.side_to_move(node.state);
        node.type = node.side == prover_side(spec) ? NodeType::Or : NodeType::And;
        if (const auto truth = leaf_truth(game, spec, node.state, depth)) {
            node.numbers = *truth ? ProofNumbers{0, kInfinity} : ProofNumbers{kInfinity, 0};
        } else {
            node.untried = game.legal_moves(node.state);
            if (node.untried.empty())
                throw std::logic_error("終局でないのに合法手がありません");
            // 末尾から取り出すため、評価器があれば事前確率の昇順、なければseedで並べる
            std::shuffle(node.untried.begin(), node.untried.end(), rng);
            if (config.evaluator != nullptr) {
                std::stable_sort(node.untried.begin(), node.untried.end(), [&](const auto& a, const auto& b) {
                    return config.evaluator->prior(node.state, a) < config.evaluator->prior(node.state, b);
                });
            }
            node.numbers = update(node.type, {}, node.untried.size());
        }
        nodes.push_back(std::move(node));
        return nodes.size() - 1;
    }

    /* {"責務": "expand: 未展開手を1つ子にする", "引数": {"index": "親"}, "戻り値": {"child": "子の添字"}, "副作用": "木を更新する"} */
    std::size_t expand(const std::size_t index) {
        const std::string move = nodes[index].untried.back();
        nodes[index].untried.pop_back();
        const double prior = config.evaluator != nullptr ? config.evaluator->prior(nodes[index].state, move) : 1.0;
        const std::size_t child = add(game.apply(nodes[index].state, move), move, nodes[index].depth + 1, prior);
        nodes[index].children.push_back(child);
        return child;
    }

    /* {"責務": "select: 未確定の子から方式に応じて1つ選ぶ", "処理": ["1: UCB1かPUCTを計算する", "2: PN-MCTSは手番の目的の証明数順位を加える"], "引数": {"index": "親"}, "戻り値": {"child": "子の添字"}} */
    [[nodiscard]] std::size_t select(const std::size_t index) const {
        const Node& parent = nodes[index];
        const bool use_solved = config.variant != Variant::Uct;
        const bool use_rank = config.variant == Variant::PnMcts || config.variant == Variant::PnBudget;
        // ORは証明数、ANDは反証数が小さいほど手番側に有望
        const auto goal = [&](const std::size_t child) {
            return parent.type == NodeType::Or ? nodes[child].numbers.pn : nodes[child].numbers.dn;
        };
        std::vector<std::uint32_t> ranks;
        for (const std::size_t child : parent.children)
            ranks.push_back(goal(child));
        std::sort(ranks.begin(), ranks.end());
        ranks.erase(std::unique(ranks.begin(), ranks.end()), ranks.end());
        std::size_t best = parent.children.front();
        double best_score = -1.0;
        for (const std::size_t child : parent.children) {
            const Node& node = nodes[child];
            if (use_solved && solved(node))
                continue;
            const double q = node.n == 0 ? 0.5 : from_side(node.w / static_cast<double>(node.n), parent.side);
            double score = q;
            if (config.evaluator != nullptr) {
                score += config.exploration * node.prior * std::sqrt(static_cast<double>(parent.n)) /
                         (1.0 + static_cast<double>(node.n));
            } else {
                score += config.exploration *
                         std::sqrt(std::log(static_cast<double>(parent.n) + 1.0) / (static_cast<double>(node.n) + 1.0));
            }
            if (use_rank) {
                const auto rank = std::lower_bound(ranks.begin(), ranks.end(), goal(child)) - ranks.begin() + 1;
                score += config.pn_weight * (1.0 - static_cast<double>(rank) / static_cast<double>(ranks.size()));
            }
            if (score > best_score) {
                best = child;
                best_score = score;
            }
        }
        return best;
    }

    /* {"責務": "most_proving: 根の証明数を決めている未確定の子を返す", "引数": {"index": "親"}, "戻り値": {"child": "ORは最小pn、ANDは最小dnの子"}} */
    [[nodiscard]] std::size_t most_proving(const std::size_t index) const {
        const Node& parent = nodes[index];
        std::size_t best = parent.children.front();
        std::uint64_t best_value = ~std::uint64_t{0};
        for (const std::size_t child : parent.children) {
            const Node& node = nodes[child];
            const std::uint64_t value = parent.type == NodeType::Or ? node.numbers.pn : node.numbers.dn;
            if (!solved(node) && value < best_value) {
                best = child;
                best_value = value;
            }
        }
        return best;
    }

    /* {"責務": "rollout: 末端か評価器か無作為対局で先手視点の価値を推定する。証明には使わない", "引数": {"index": "節点"}, "戻り値": {"value": "0以上1以下。打切りは0.5"}} */
    double rollout(const std::size_t index) {
        std::string state = nodes[index].state;
        for (std::uint32_t ply = 0;; ++ply) {
            if (const auto outcome = game.terminal(state))
                return *outcome == Outcome::FirstWins ? 1.0 : *outcome == Outcome::Draw ? 0.5 : 0.0;
            if (ply == 0 && config.evaluator != nullptr)
                return config.evaluator->value(state);
            if (ply >= config.rollout_limit)
                return 0.5;
            const std::vector<std::string> moves = game.legal_moves(state);
            if (moves.empty())
                throw std::logic_error("終局でないのに合法手がありません");
            state = game.apply(state, moves[rng() % moves.size()]);
        }
    }

    /* {"責務": "simulate: 1回の選択、展開、統計の更新、証明数の更新を行う", "引数": {"proof": "証明優先ならtrue"}, "戻り値": {}, "副作用": "木を更新する"} */
    void simulate(const bool proof) {
        std::vector<std::size_t> path{0};
        while (!solved(nodes[path.back()]) ||
               (config.variant == Variant::Uct && !nodes[path.back()].children.empty())) {
            const std::size_t current = path.back();
            if (!nodes[current].untried.empty()) {
                path.push_back(expand(current));
                break;
            }
            if (nodes[current].children.empty())
                break;
            path.push_back(proof ? most_proving(current) : select(current));
        }
        const double value = config.variant == Variant::ProofNumberSearch ? 0.5 : rollout(path.back());
        for (const std::size_t index : path) {
            nodes[index].w += value;
            ++nodes[index].n;
        }
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
            Node& node = nodes[*it];
            if (node.children.empty())
                continue;
            std::vector<ProofNumbers> children;
            children.reserve(node.children.size());
            for (const std::size_t child : node.children)
                children.push_back(nodes[child].numbers);
            node.numbers = update(node.type, children, node.untried.size());
        }
    }

    /* {"責務": "certify: 確定した部分木から証跡を作る", "引数": {"index": "確定節点", "truth": "真偽"}, "戻り値": {"node": "証跡"}} */
    [[nodiscard]] CertificateNode certify(const std::size_t index, const bool truth) const {
        const Node& node = nodes[index];
        CertificateNode result{node.move, {}};
        const bool universal = (node.type == NodeType::And) == truth;
        for (const std::size_t child : node.children) {
            const bool matches = truth ? nodes[child].numbers.pn == 0 : nodes[child].numbers.dn == 0;
            if (!matches)
                continue;
            result.children.push_back(certify(child, truth));
            if (!universal)
                break;
        }
        return result;
    }

    /* {"責務": "choose: 根の着手を選ぶ", "処理": ["1: 証明側の手番では証明済みの子を選ぶ", "2: 相手の手番では反証済みの命題なら反証する子を選び、証明済みの子は代替があれば避ける", "3: 残りは訪問回数と平均で選ぶ。純PNは証明数で選ぶ"], "引数": {}, "戻り値": {"index": "子の添字。子が無ければ0"}} */
    [[nodiscard]] std::size_t choose() const {
        const Node& root = nodes.front();
        const bool aware = config.variant != Variant::Uct;
        const bool mover_proves = root.type == NodeType::Or;
        const auto rank = [&](const std::size_t index) {
            const Node& node = nodes[index];
            int tier = 1;
            if (aware && mover_proves && node.numbers.pn == 0)
                tier = 2;
            if (aware && !mover_proves && node.numbers.pn == 0)
                tier = 0;
            if (aware && !mover_proves && node.numbers.dn == 0 && root.numbers.dn == 0)
                tier = 2;
            double primary = static_cast<double>(node.n);
            if (config.variant == Variant::ProofNumberSearch)
                primary = -static_cast<double>(mover_proves ? node.numbers.pn : node.numbers.dn);
            const double mean = node.n == 0 ? 0.5 : from_side(node.w / static_cast<double>(node.n), root.side);
            return std::make_tuple(tier, primary, mean);
        };
        std::size_t best = 0;
        for (const std::size_t child : root.children) {
            if (best == 0 || rank(child) > rank(best))
                best = child;
        }
        return best;
    }
};

} // namespace

/* {"責務": "search: 木構造で探索する", "引数": {"game": "ゲーム", "spec": "命題", "config": "設定"}, "戻り値": {"report": "探索結果"}, "エラー": {"std::invalid_argument": "版の不一致か不正な設定"}} */
SearchReport search(const ProofGame& game, const PropositionSpec& spec, const SearchConfig& config) {
    if (spec.ruleset != game.rule_version())
        throw std::invalid_argument("命題のルール版がゲームと一致しません");
    if (config.max_nodes == 0 || !(config.proof_fraction >= 0.0 && config.proof_fraction <= 1.0))
        throw std::invalid_argument("探索設定が不正です");
    Tree tree{game, spec, config, std::mt19937(config.seed)};
    tree.add(spec.root_state, "", 0, 1.0);
    SearchReport report;
    const auto start = std::chrono::steady_clock::now();
    const bool root_leaf = tree.nodes.front().untried.empty();
    // 通常MCTSは確定しても停止せず、予算を使い切る
    const bool aware = config.variant != Variant::Uct;
    double fraction = config.variant == Variant::PnBudget            ? config.proof_fraction
                      : config.variant == Variant::ProofNumberSearch ? 1.0
                                                                     : 0.0;
    double credit = 0.0;
    ProofNumbers window = tree.nodes.front().numbers;
    while (true) {
        if (root_leaf) {
            report.stop = StopReason::NoLegalMove;
        } else if (aware && solved(tree.nodes.front())) {
            report.stop = StopReason::Solved;
        } else if (config.cancelled && config.cancelled()) {
            report.stop = StopReason::Cancelled;
        } else if (report.simulations >= config.simulations) {
            report.stop = StopReason::SimulationBudget;
        } else if (tree.nodes.size() >= config.max_nodes) {
            report.stop = StopReason::NodeLimit;
        } else if (config.time_limit && std::chrono::steady_clock::now() - start >= *config.time_limit) {
            report.stop = StopReason::Deadline;
        } else {
            credit += fraction;
            const bool proof = credit >= 1.0;
            if (proof)
                credit -= 1.0;
            tree.simulate(proof);
            ++report.simulations;
            report.proof_simulations += proof ? 1 : 0;
            // 動的配分は一定回数ごとに根の証明数が動いたかを見る。通常探索を25%以上残す（#436 仮の値）
            if (config.dynamic_budget && config.variant == Variant::PnBudget && report.simulations % 64 == 0) {
                const ProofNumbers now = tree.nodes.front().numbers;
                const bool moved = now.pn != window.pn || now.dn != window.dn;
                fraction = std::clamp(fraction * (moved ? 1.25 : 0.8), 0.05, 0.75); // #436 仮の値
                window = now;
            }
            continue;
        }
        break;
    }
    const Node& root = tree.nodes.front();
    report.nodes = tree.nodes.size();
    if (root.n > 0)
        report.value = from_side(root.w / static_cast<double>(root.n), root.side);
    for (const std::size_t index : root.children) {
        const Node& child = tree.nodes[index];
        report.children.push_back({child.move, child.n,
                                   child.n == 0 ? 0.5 : from_side(child.w / static_cast<double>(child.n), root.side),
                                   child.numbers, aware ? status_of(child.numbers) : ProofStatus::Unknown});
    }
    if (!root_leaf) {
        const std::size_t best = tree.choose();
        // 1回も展開できない場合も合法手を返す
        report.move = best != 0 ? tree.nodes[best].move : root.untried.back();
    }
    if (aware) {
        report.status = status_of(root.numbers);
        if (report.status != ProofStatus::Unknown) {
            const bool truth = report.status == ProofStatus::Proven;
            report.certificate = Certificate{spec, truth, tree.certify(0, truth)};
        }
    }
    return report;
}

} // namespace kadoka::proof_number
