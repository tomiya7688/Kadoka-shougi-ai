#pragma once

// {
//   責務: [MctsSearcher: TreeSearchStrategy（UCT・PUCT）で子を選ぶ MCTS を Searcher v1 の契約で提供する],
//   依存: [search_support.hpp] [kadoka_shogi_tree_strategy]
// }

#include "kadoka/search_family/detail/search_support.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::search_family {

// {
//   責務: [MctsSearcher: 乱数の playout を使わず、葉を静的評価する決定的な MCTS を行う],
//   処理: [1: 戦略で子を選んで降りる] [2: 未作成の子を1つ作って評価する] [3: 値を手番の視点で根まで反映する],
//   フィールド: [model_: ゲーム境界（参照）] [strategy_: 子の選択戦略（参照）] [value_scale_: 評価値を -1〜1 にする尺度],
//   補足: [値は tanh(評価値 / value_scale)。事前確率は一様（Policy は #211）。node_limit は反復回数の上限。
//   chance node は非対応（乱数の seed の契約が #208 に依存する）]
// }
template <class State, class Action> class MctsSearcher final : public Searcher<State, Action> {
  public:
    // {
    //   責務: [MctsSearcher: ゲーム境界・選択戦略・尺度を指定して作る],
    //   引数: [model: ゲーム境界] [strategy: UCT や PUCT などの戦略（いずれも探索器の寿命の間は生存していること）]
    //   [value_scale: 評価値の尺度（正の有限値）],
    //   戻り値: [searcher: 作った探索器],
    //   エラー: [value_scale が正の有限値でなければ invalid_argument]
    // }
    MctsSearcher(const GameModel<State, Action>& model, const tree_strategy::TreeSearchStrategy& strategy,
                 double value_scale)
        : model_(model), strategy_(strategy), value_scale_(value_scale) {
        if (!(value_scale_ > 0.0) || !std::isfinite(value_scale_))
            throw std::invalid_argument("value_scale must be positive and finite");
    }

    // {
    //   責務: [family: 方式を返す],
    //   戻り値: [family: SearchFamily::Mcts]
    // }
    [[nodiscard]] SearchFamily family() const override {
        return SearchFamily::Mcts;
    }

    // {
    //   責務: [name: 表示名を返す],
    //   戻り値: [name: "mcts_" に戦略名を付けた値]
    // }
    [[nodiscard]] std::string name() const override {
        return "mcts_" + strategy_.name();
    }

    // {
    //   責務: [search: 予算の回数だけ反復し、訪問回数が最も多い手を選ぶ],
    //   処理: [1: 根を検査する] [2: 上限まで反復する] [3: 訪問回数、同数なら平均価値で手を選ぶ],
    //   引数: [root: 根の状態] [settings: 共通設定（family は Mcts。max_depth は木の深さの上限）],
    //   戻り値: [report: 結果。score は -1〜1。depth_reached は木の最大の深さ。completion_ratio は反復回数 / node_limit。
    //   confidence は空。stop_reason は NodeLimit・TimeLimit・NoAction のいずれか],
    //   エラー: [方式の不一致、値域外、chance node なら invalid_argument]
    // }
    [[nodiscard]] SearchReport<Action> search(const State& root, const SearchSettings& settings) const override {
        auto actions = detail::root_actions(model_, root, settings, SearchFamily::Mcts);
        SearchReport<Action> report;
        if (actions.empty())
            return report;
        report.best_action = actions.front();

        std::vector<Node> tree;
        tree.push_back(make_node(root, std::move(actions)));
        detail::BudgetMeter meter(settings.budget);
        while (meter.spend())
            report.depth_reached = std::max(report.depth_reached, iterate(tree, settings.max_depth));

        const Node& top = tree.front();
        std::optional<std::size_t> best;
        for (std::size_t i = 0; i < top.stats.size(); ++i) {
            const auto& child = top.stats[i];
            if (child.visits == 0)
                continue;
            if (!best.has_value() || child.visits > top.stats[*best].visits ||
                (child.visits == top.stats[*best].visits && child.mean_value() > top.stats[*best].mean_value()))
                best = i;
        }
        if (best.has_value()) {
            report.best_action = top.actions[*best];
            report.score = top.stats[*best].mean_value();
        }
        report.nodes = meter.used();
        report.completion_ratio = static_cast<double>(meter.used()) / static_cast<double>(settings.budget.node_limit);
        report.stop_reason = *meter.stop();
        return report;
    }

  private:
    // {
    //   責務: [Node: 探索木の1点（状態と子の統計）を保持する],
    //   フィールド: [state: 状態] [actions: 合法手（終局なら空）] [stats: 子の統計（この node の手番側の視点）]
    //   [children: 子の node の添字（未作成は0。0は根なので子にならない）]
    // }
    struct Node {
        State state;
        std::vector<Action> actions;
        std::vector<tree_strategy::ChildStats> stats;
        std::vector<std::size_t> children;
    };

    // {
    //   責務: [make_node: 合法手と一様な事前確率を持つ node を作る],
    //   引数: [state: 状態] [actions: 合法手（終局なら空）],
    //   戻り値: [node: 作った node]
    // }
    [[nodiscard]] static Node make_node(State state, std::vector<Action> actions) {
        const std::size_t count = actions.size();
        const double prior = count == 0 ? 0.0 : 1.0 / static_cast<double>(count);
        return Node{std::move(state), std::move(actions),
                    std::vector<tree_strategy::ChildStats>(count, tree_strategy::ChildStats{0, 0.0, prior}),
                    std::vector<std::size_t>(count, 0)};
    }

    // {
    //   責務: [leaf_value: 状態の手番側の値を -1〜1 で返す],
    //   引数: [state: 状態],
    //   戻り値: [value: 終局の値または静的評価を tanh で縮めた値]
    // }
    [[nodiscard]] double leaf_value(const State& state) const {
        const auto terminal = model_.terminal_value(state);
        return std::tanh((terminal.has_value() ? *terminal : model_.evaluate(state)) / value_scale_);
    }

    // {
    //   責務: [iterate: 選択・展開・評価・反映を1回行う],
    //   引数: [tree: 探索木] [max_depth: 木の深さの上限],
    //   戻り値: [depth: 今回降りた深さ],
    //   副作用: [木の統計が変わり、node が増えることがある],
    //   エラー: [chance node なら invalid_argument]
    // }
    [[nodiscard]] int iterate(std::vector<Node>& tree, int max_depth) const {
        std::vector<std::pair<std::size_t, std::size_t>> path;
        std::size_t current = 0;
        std::optional<double> value;
        while (!value.has_value()) {
            if (tree[current].actions.empty() || path.size() >= static_cast<std::size_t>(max_depth)) {
                value = leaf_value(tree[current].state);
                break;
            }
            const std::size_t pick = *strategy_.select_child(tree[current].stats);
            path.emplace_back(current, pick);
            if (tree[current].children[pick] != 0) {
                current = tree[current].children[pick];
                continue;
            }
            State next = model_.apply(tree[current].state, tree[current].actions[pick]);
            if (!model_.chance_outcomes(next).empty())
                throw std::invalid_argument("MctsSearcher does not support chance nodes");
            std::vector<Action> actions;
            if (!model_.terminal_value(next).has_value())
                actions = model_.legal_actions(next);
            value = leaf_value(next);
            tree[current].children[pick] = tree.size();
            current = tree.size();
            tree.push_back(make_node(std::move(next), std::move(actions)));
        }
        std::size_t child = current;
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
            value = detail::from_view_of(model_, tree[it->first].state, tree[child].state, *value);
            tree_strategy::backup(tree[it->first].stats[it->second], *value);
            child = it->first;
        }
        return static_cast<int>(path.size());
    }

    const GameModel<State, Action>& model_;
    const tree_strategy::TreeSearchStrategy& strategy_;
    double value_scale_;
};

} // namespace kadoka::search_family
