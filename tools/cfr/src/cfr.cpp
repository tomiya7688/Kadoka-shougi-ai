#include "kadoka/cfr/cfr.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::cfr {
namespace {

/* {"責務": "確率の和を検査する許容誤差", "値": 1e-9} */
constexpr double kProbabilityTolerance = 1e-9;

/* {
  "責務": "値が有限かを検査する",
  "処理": ["1: 有限でなければ invalid_argument を送出する"],
  "引数": {"value": "検査する値", "what": "エラー文に出す名前"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "有限でない時 invalid_argument"
} */
void check_finite(double value, const std::string& what) {
    if (!std::isfinite(value))
        throw std::invalid_argument(what + " は有限な値である必要があります");
}

/* {
  "責務": "regret の列から regret matching の戦略を作る",
  "処理": [
    "1: 正の regret の合計を求める",
    "2: 合計が正なら正の regret の比例配分、0なら一様にする"
  ],
  "引数": {"regret": "行動ごとの regret"},
  "戻り値": {"strategy": "行動ごとの確率（空なら空）"},
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<double> regret_matching(const std::vector<double>& regret) {
    std::vector<double> strategy(regret.size(), 0.0);
    if (regret.empty())
        return strategy;
    double positive = 0.0;
    for (const double value : regret)
        positive += std::max(value, 0.0);
    if (positive > 0.0) {
        for (std::size_t a = 0; a < regret.size(); ++a)
            strategy[a] = std::max(regret[a], 0.0) / positive;
    } else {
        std::fill(strategy.begin(), strategy.end(), 1.0 / static_cast<double>(regret.size()));
    }
    return strategy;
}

/* {
  "責務": "重み付き和を正規化して確率の列にする",
  "処理": [
    "1: 和が正なら各要素を和で割る",
    "2: 和が0なら一様にする"
  ],
  "引数": {"sums": "非負の重み付き和"},
  "戻り値": {"strategy": "行動ごとの確率（空なら空）"},
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<double> normalize(const std::vector<double>& sums) {
    std::vector<double> strategy(sums.size(), 0.0);
    if (sums.empty())
        return strategy;
    double total = 0.0;
    for (const double value : sums)
        total += value;
    if (total > 0.0) {
        for (std::size_t a = 0; a < sums.size(); ++a)
            strategy[a] = sums[a] / total;
    } else {
        std::fill(strategy.begin(), strategy.end(), 1.0 / static_cast<double>(sums.size()));
    }
    return strategy;
}

} // namespace

GameTree::GameTree(int num_players) : num_players_(num_players) {
    if (num_players < 1)
        throw std::invalid_argument("プレイヤー数は1以上である必要があります");
}

int GameTree::add_terminal(std::vector<double> utility) {
    if (static_cast<int>(utility.size()) != num_players_)
        throw std::invalid_argument("終局の利得の個数がプレイヤー数と一致しません");
    for (std::size_t p = 0; p < utility.size(); ++p)
        check_finite(utility[p], "終局の利得");
    GameNode node;
    node.kind = NodeKind::Terminal;
    node.utility = std::move(utility);
    nodes_.push_back(std::move(node));
    return static_cast<int>(nodes_.size()) - 1;
}

int GameTree::add_chance(std::vector<int> children, std::vector<double> probabilities) {
    if (children.empty() || children.size() != probabilities.size())
        throw std::invalid_argument("偶然の節の子と確率は1つ以上で同じ個数である必要があります");
    double total = 0.0;
    for (const int child : children) {
        if (child < 0 || child >= static_cast<int>(nodes_.size()))
            throw std::invalid_argument("偶然の節の子の番号が範囲外です");
    }
    for (const double probability : probabilities) {
        check_finite(probability, "偶然の確率");
        if (probability < 0.0)
            throw std::invalid_argument("偶然の確率は0以上である必要があります");
        total += probability;
    }
    if (std::fabs(total - 1.0) > kProbabilityTolerance)
        throw std::invalid_argument("偶然の確率の和は1である必要があります");
    GameNode node;
    node.kind = NodeKind::Chance;
    node.children = std::move(children);
    node.probabilities = std::move(probabilities);
    nodes_.push_back(std::move(node));
    return static_cast<int>(nodes_.size()) - 1;
}

int GameTree::add_player_node(int player, int info_set, std::vector<int> children) {
    if (player < 0 || player >= num_players_)
        throw std::invalid_argument("手番のプレイヤー番号が範囲外です");
    if (info_set < 0)
        throw std::invalid_argument("情報集合の番号は0以上である必要があります");
    if (children.empty())
        throw std::invalid_argument("手番の節には行動（子）が1つ以上必要です");
    for (const int child : children) {
        if (child < 0 || child >= static_cast<int>(nodes_.size()))
            throw std::invalid_argument("手番の節の子の番号が範囲外です");
    }
    const auto index = static_cast<std::size_t>(info_set);
    if (index >= info_owner_.size()) {
        info_owner_.resize(index + 1, -1);
        info_actions_.resize(index + 1, 0);
    }
    const int actions = static_cast<int>(children.size());
    if (info_owner_[index] == -1) {
        info_owner_[index] = player;
        info_actions_[index] = actions;
    } else if (info_owner_[index] != player || info_actions_[index] != actions) {
        throw std::invalid_argument("同じ情報集合の所有者または行動数が食い違っています");
    }
    GameNode node;
    node.kind = NodeKind::Player;
    node.player = player;
    node.info_set = info_set;
    node.children = std::move(children);
    nodes_.push_back(std::move(node));
    return static_cast<int>(nodes_.size()) - 1;
}

void GameTree::set_root(int node) {
    if (node < 0 || node >= static_cast<int>(nodes_.size()))
        throw std::invalid_argument("根の番号が範囲外です");
    root_ = node;
}

void GameTree::validate() const {
    if (root_ < 0)
        throw std::invalid_argument("根が設定されていません");
    const auto size = nodes_.size();
    std::vector<int> parents(size, 0);
    for (const GameNode& node : nodes_) {
        for (const int child : node.children)
            ++parents[static_cast<std::size_t>(child)];
    }
    if (parents[static_cast<std::size_t>(root_)] != 0)
        throw std::invalid_argument("根が別の節の子になっています");
    for (std::size_t id = 0; id < size; ++id) {
        if (static_cast<int>(id) != root_ && parents[id] != 1)
            throw std::invalid_argument("節の親は1つである必要があります（共有または孤立は不可）");
    }
    std::vector<bool> visited(size, false);
    std::vector<int> stack{root_};
    std::size_t count = 0;
    while (!stack.empty()) {
        const int id = stack.back();
        stack.pop_back();
        const auto index = static_cast<std::size_t>(id);
        if (visited[index])
            throw std::invalid_argument("ゲーム木に循環があります");
        visited[index] = true;
        ++count;
        for (const int child : nodes_[index].children)
            stack.push_back(child);
    }
    if (count != size)
        throw std::invalid_argument("根から到達できない節があります");
}

const GameNode& GameTree::node(int id) const {
    if (id < 0 || id >= static_cast<int>(nodes_.size()))
        throw std::out_of_range("節の番号が範囲外です");
    return nodes_[static_cast<std::size_t>(id)];
}

int GameTree::root() const {
    return root_;
}

int GameTree::num_players() const {
    return num_players_;
}

int GameTree::num_info_sets() const {
    return static_cast<int>(info_owner_.size());
}

int GameTree::num_actions(int info_set) const {
    if (info_set < 0 || info_set >= num_info_sets())
        throw std::out_of_range("情報集合の番号が範囲外です");
    return info_actions_[static_cast<std::size_t>(info_set)];
}

int GameTree::owner(int info_set) const {
    if (info_set < 0 || info_set >= num_info_sets())
        throw std::out_of_range("情報集合の番号が範囲外です");
    return info_owner_[static_cast<std::size_t>(info_set)];
}

CfrSolver::CfrSolver(const GameTree& tree, CfrOptions options) : tree_(tree), options_(options) {
    tree_.validate();
    check_finite(options_.dcfr.alpha, "alpha");
    check_finite(options_.dcfr.beta, "beta");
    check_finite(options_.dcfr.gamma, "gamma");
    if (options_.dcfr.alpha < 0.0 || options_.dcfr.beta < 0.0 || options_.dcfr.gamma < 0.0)
        throw std::invalid_argument("割引指数は0以上である必要があります");
    const auto info_count = static_cast<std::size_t>(tree_.num_info_sets());
    regret_.resize(info_count);
    strategy_sum_.resize(info_count);
    pending_.resize(info_count);
    for (std::size_t s = 0; s < info_count; ++s) {
        const auto actions = static_cast<std::size_t>(tree_.num_actions(static_cast<int>(s)));
        regret_[s].assign(actions, 0.0);
        strategy_sum_[s].assign(actions, 0.0);
        pending_[s].assign(actions, 0.0);
    }
}

void CfrSolver::run(int iterations) {
    if (iterations < 0)
        throw std::invalid_argument("反復回数は0以上である必要があります");
    const int player_count = tree_.num_players();
    for (int k = 0; k < iterations; ++k) {
        const int t = iterations_ + 1;
        if (options_.variant == Variant::Dcfr)
            discount(t);
        // CFR+ は反復番号で平均戦略に重みをつける（線形平均）。CFR と DCFR は一様な重み。
        const double avg_weight = options_.variant == Variant::CfrPlus ? static_cast<double>(t) : 1.0;
        for (int player = 0; player < player_count; ++player) {
            for (auto& values : pending_)
                std::fill(values.begin(), values.end(), 0.0);
            std::vector<double> reach(static_cast<std::size_t>(player_count) + 1, 1.0);
            walk(tree_.root(), player, reach, avg_weight);
            apply_pending(player);
        }
        ++iterations_;
    }
}

int CfrSolver::iterations() const {
    return iterations_;
}

std::vector<double> CfrSolver::current_strategy(int info_set) const {
    check_info_set(info_set);
    return regret_matching(regret_[static_cast<std::size_t>(info_set)]);
}

std::vector<double> CfrSolver::average_strategy(int info_set) const {
    check_info_set(info_set);
    return normalize(strategy_sum_[static_cast<std::size_t>(info_set)]);
}

const std::vector<double>& CfrSolver::regret(int info_set) const {
    check_info_set(info_set);
    return regret_[static_cast<std::size_t>(info_set)];
}

const std::vector<double>& CfrSolver::strategy_sum(int info_set) const {
    check_info_set(info_set);
    return strategy_sum_[static_cast<std::size_t>(info_set)];
}

double CfrSolver::average_value(int player) const {
    if (player < 0 || player >= tree_.num_players())
        throw std::out_of_range("プレイヤー番号が範囲外です");
    return average_walk(tree_.root(), player);
}

double CfrSolver::walk(int node_id, int player, const std::vector<double>& reach, double avg_weight) {
    const GameNode& node = tree_.node(node_id);
    const auto last = reach.size() - 1; // 末尾は偶然の到達確率
    if (node.kind == NodeKind::Terminal)
        return node.utility[static_cast<std::size_t>(player)];
    if (node.kind == NodeKind::Chance) {
        double value = 0.0;
        for (std::size_t k = 0; k < node.children.size(); ++k) {
            std::vector<double> next = reach;
            next[last] *= node.probabilities[k];
            value += node.probabilities[k] * walk(node.children[k], player, next, avg_weight);
        }
        return value;
    }
    const auto info = static_cast<std::size_t>(node.info_set);
    const std::vector<double> sigma = regret_matching(regret_[info]);
    const std::size_t actions = node.children.size();
    const auto acting = static_cast<std::size_t>(node.player);
    if (node.player == player) {
        // 対戦相手と偶然の到達確率だけで重み付けした counterfactual な到達確率。
        double opponent_reach = reach[last];
        for (std::size_t q = 0; q < last; ++q) {
            if (q != acting)
                opponent_reach *= reach[q];
        }
        std::vector<double> action_value(actions, 0.0);
        double node_value = 0.0;
        for (std::size_t a = 0; a < actions; ++a) {
            std::vector<double> next = reach;
            next[acting] *= sigma[a];
            action_value[a] = walk(node.children[a], player, next, avg_weight);
            node_value += sigma[a] * action_value[a];
        }
        for (std::size_t a = 0; a < actions; ++a) {
            pending_[info][a] += opponent_reach * (action_value[a] - node_value);
            strategy_sum_[info][a] += avg_weight * reach[acting] * sigma[a];
        }
        return node_value;
    }
    // 更新対象でないプレイヤーの手番は、現在の戦略で重み付けして進める。
    double value = 0.0;
    for (std::size_t a = 0; a < actions; ++a) {
        std::vector<double> next = reach;
        next[acting] *= sigma[a];
        value += sigma[a] * walk(node.children[a], player, next, avg_weight);
    }
    return value;
}

double CfrSolver::average_walk(int node_id, int player) const {
    const GameNode& node = tree_.node(node_id);
    if (node.kind == NodeKind::Terminal)
        return node.utility[static_cast<std::size_t>(player)];
    if (node.kind == NodeKind::Chance) {
        double value = 0.0;
        for (std::size_t k = 0; k < node.children.size(); ++k)
            value += node.probabilities[k] * average_walk(node.children[k], player);
        return value;
    }
    const std::vector<double> strategy = average_strategy(node.info_set);
    double value = 0.0;
    for (std::size_t a = 0; a < node.children.size(); ++a)
        value += strategy[a] * average_walk(node.children[a], player);
    return value;
}

void CfrSolver::apply_pending(int player) {
    for (std::size_t s = 0; s < regret_.size(); ++s) {
        if (tree_.owner(static_cast<int>(s)) != player)
            continue;
        for (std::size_t a = 0; a < regret_[s].size(); ++a) {
            const double updated = regret_[s][a] + pending_[s][a];
            regret_[s][a] = options_.variant == Variant::CfrPlus ? std::max(updated, 0.0) : updated;
        }
    }
}

void CfrSolver::discount(int t) {
    const auto dt = static_cast<double>(t);
    const DcfrParams& params = options_.dcfr;
    const double plus = std::pow(dt, params.alpha) / (std::pow(dt, params.alpha) + 1.0);
    const double minus = std::pow(dt, params.beta) / (std::pow(dt, params.beta) + 1.0);
    const double average = std::pow(dt / (dt + 1.0), params.gamma);
    for (auto& values : regret_) {
        for (double& value : values)
            value *= value > 0.0 ? plus : minus;
    }
    for (auto& values : strategy_sum_) {
        for (double& value : values)
            value *= average;
    }
}

void CfrSolver::check_info_set(int info_set) const {
    if (info_set < 0 || info_set >= static_cast<int>(regret_.size()))
        throw std::out_of_range("情報集合の番号が範囲外です");
}


std::size_t sample_index(const std::vector<double>& probabilities, const double u) {
    if (probabilities.empty())
        throw std::invalid_argument("サンプリングの確率は1つ以上必要です");
    if (!(u >= 0.0 && u < 1.0))
        throw std::invalid_argument("サンプリングの乱数は0以上1未満である必要があります");
    for (const double probability : probabilities) {
        check_finite(probability, "サンプリングの確率");
        if (probability < 0.0)
            throw std::invalid_argument("サンプリングの確率は0以上である必要があります");
    }
    double cumulative = 0.0;
    std::size_t last_positive = probabilities.size();
    for (std::size_t a = 0; a < probabilities.size(); ++a) {
        if (probabilities[a] > 0.0)
            last_positive = a;
        cumulative += probabilities[a];
        // 確率が0の添字では累積が変わらないため、u を超えるのは確率が正の添字だけになる。
        if (u < cumulative)
            return a;
    }
    // 丸め誤差で累積が u に届かなければ、確率が正の最後の添字を選ぶ。
    if (last_positive == probabilities.size())
        throw std::invalid_argument("確率が全て0のため行動を選べません");
    return last_positive;
}

ExternalSamplingSolver::ExternalSamplingSolver(const GameTree& tree, const std::uint64_t seed)
    : tree_(tree), rng_(seed) {
    tree_.validate();
    if (tree_.num_players() < 2)
        throw std::invalid_argument("外部サンプリングは2人以上のゲームを対象とします");
    const auto sets = static_cast<std::size_t>(tree_.num_info_sets());
    regret_.resize(sets);
    strategy_sum_.resize(sets);
    pending_.resize(sets);
    for (std::size_t s = 0; s < sets; ++s) {
        const auto actions = static_cast<std::size_t>(tree_.num_actions(static_cast<int>(s)));
        regret_[s].assign(actions, 0.0);
        strategy_sum_[s].assign(actions, 0.0);
        pending_[s].assign(actions, 0.0);
    }
}

void ExternalSamplingSolver::run(const int iterations) {
    if (iterations < 0)
        throw std::invalid_argument("反復回数は0以上である必要があります");
    const int player_count = tree_.num_players();
    for (int k = 0; k < iterations; ++k) {
        for (int player = 0; player < player_count; ++player) {
            for (auto& values : pending_)
                std::fill(values.begin(), values.end(), 0.0);
            sampled_walk(tree_.root(), player, 1.0);
            apply_pending(player);
        }
        ++iterations_;
    }
}

int ExternalSamplingSolver::iterations() const {
    return iterations_;
}

std::vector<double> ExternalSamplingSolver::current_strategy(const int info_set) const {
    check_info_set(info_set);
    return regret_matching(regret_[static_cast<std::size_t>(info_set)]);
}

std::vector<double> ExternalSamplingSolver::average_strategy(const int info_set) const {
    check_info_set(info_set);
    return normalize(strategy_sum_[static_cast<std::size_t>(info_set)]);
}

const std::vector<double>& ExternalSamplingSolver::regret(const int info_set) const {
    check_info_set(info_set);
    return regret_[static_cast<std::size_t>(info_set)];
}

const std::vector<double>& ExternalSamplingSolver::strategy_sum(const int info_set) const {
    check_info_set(info_set);
    return strategy_sum_[static_cast<std::size_t>(info_set)];
}

double ExternalSamplingSolver::average_value(const int player) const {
    if (player < 0 || player >= tree_.num_players())
        throw std::out_of_range("プレイヤー番号が範囲外です");
    return average_walk(tree_.root(), player);
}

double ExternalSamplingSolver::sampled_walk(const int node_id, const int player, const double own_reach) {
    const GameNode& node = tree_.node(node_id);
    if (node.kind == NodeKind::Terminal)
        return node.utility[static_cast<std::size_t>(player)];
    if (node.kind == NodeKind::Chance) {
        // 偶然は確率に従って1つ選ぶ。到達確率はサンプリングが表すため、重みは掛けない。
        const std::size_t chosen = sample_index(node.probabilities, uniform());
        return sampled_walk(node.children[chosen], player, own_reach);
    }
    const auto info = static_cast<std::size_t>(node.info_set);
    const std::vector<double> sigma = regret_matching(regret_[info]);
    const std::size_t actions = node.children.size();
    if (node.player == player) {
        // 自分の手番は全行動をたどり、regret の増分と平均戦略の和（自分の到達確率で重み付け）を集める。
        std::vector<double> action_value(actions, 0.0);
        double node_value = 0.0;
        for (std::size_t a = 0; a < actions; ++a) {
            action_value[a] = sampled_walk(node.children[a], player, own_reach * sigma[a]);
            node_value += sigma[a] * action_value[a];
        }
        for (std::size_t a = 0; a < actions; ++a) {
            pending_[info][a] += action_value[a] - node_value;
            strategy_sum_[info][a] += own_reach * sigma[a];
        }
        return node_value;
    }
    // 対戦相手の手番は、現在の戦略に従って行動を1つ選ぶ。
    const std::size_t chosen = sample_index(sigma, uniform());
    return sampled_walk(node.children[chosen], player, own_reach);
}

double ExternalSamplingSolver::average_walk(const int node_id, const int player) const {
    const GameNode& node = tree_.node(node_id);
    if (node.kind == NodeKind::Terminal)
        return node.utility[static_cast<std::size_t>(player)];
    if (node.kind == NodeKind::Chance) {
        double value = 0.0;
        for (std::size_t k = 0; k < node.children.size(); ++k)
            value += node.probabilities[k] * average_walk(node.children[k], player);
        return value;
    }
    const std::vector<double> strategy = average_strategy(node.info_set);
    double value = 0.0;
    for (std::size_t a = 0; a < node.children.size(); ++a)
        value += strategy[a] * average_walk(node.children[a], player);
    return value;
}

void ExternalSamplingSolver::apply_pending(const int player) {
    for (std::size_t s = 0; s < regret_.size(); ++s) {
        if (tree_.owner(static_cast<int>(s)) != player)
            continue;
        for (std::size_t a = 0; a < regret_[s].size(); ++a)
            regret_[s][a] += pending_[s][a];
    }
}

double ExternalSamplingSolver::uniform() {
    // 64 ビットの整数の上位 53 ビットを使い、0以上1未満の一様な値にする（処理系に依らず同じ値になる）。
    const std::uint64_t bits = rng_() >> 11;
    return static_cast<double>(bits) * (1.0 / 9007199254740992.0);
}

void ExternalSamplingSolver::check_info_set(const int info_set) const {
    if (info_set < 0 || info_set >= static_cast<int>(regret_.size()))
        throw std::out_of_range("情報集合の番号が範囲外です");
}

} // namespace kadoka::cfr
