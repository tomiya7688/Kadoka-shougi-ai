#pragma once

// {
//   責務: [ExpectimaxSearcher: chance node を期待値で扱う反復深化の探索を Searcher v1 の契約で提供する],
//   依存: [search_support.hpp]
// }

#include "kadoka/search_family/detail/search_support.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>

namespace kadoka::search_family {

// {
//   責務: [ExpectimaxSearcher: 意思決定 node は最大値、chance node は確率の加重平均で評価する],
//   処理: [1: 深さ1から順に全幅で探索する] [2: 上限に達した深さは捨てる],
//   フィールド: [model_: ゲーム境界（参照）],
//   補足: [深さは指し手だけを数え、chance node は消費しない。chance node の直後の chance node は拒否する。
//   枝刈りはしない（値の上下限がゲーム境界に無いため）。chance node が無いゲームでは全幅の minimax になる]
// }
template <class State, class Action> class ExpectimaxSearcher final : public Searcher<State, Action> {
  public:
    // {
    //   責務: [ExpectimaxSearcher: ゲーム境界を参照して探索器を作る],
    //   引数: [model: ゲーム境界（探索器の寿命の間は生存していること）],
    //   戻り値: [searcher: 作った探索器]
    // }
    explicit ExpectimaxSearcher(const GameModel<State, Action>& model) : model_(model) {}

    // {
    //   責務: [family: 方式を返す],
    //   戻り値: [family: SearchFamily::Expectimax]
    // }
    [[nodiscard]] SearchFamily family() const override {
        return SearchFamily::Expectimax;
    }

    // {
    //   責務: [name: 表示名を返す],
    //   戻り値: [name: "expectimax"]
    // }
    [[nodiscard]] std::string name() const override {
        return "expectimax";
    }

    // {
    //   責務: [search: 反復深化の期待値探索で指す手を選ぶ],
    //   処理: [1: 根を検査する] [2: 深さごとに全ての根の手を評価する] [3: 完了した深さの結果だけを報告に残す],
    //   引数: [root: 根の状態] [settings: 共通設定（family は Expectimax）],
    //   戻り値: [report: 結果。深さ1が完了しなければ最初の合法手と depth_reached 0。confidence は空],
    //   エラー: [方式の不一致、値域外、ゲーム境界の契約違反なら invalid_argument]
    // }
    [[nodiscard]] SearchReport<Action> search(const State& root, const SearchSettings& settings) const override {
        const auto actions = detail::root_actions(model_, root, settings, SearchFamily::Expectimax);
        SearchReport<Action> report;
        if (actions.empty())
            return report;
        report.best_action = actions.front();
        report.stop_reason = StopReason::Completed;

        detail::BudgetMeter meter(settings.budget);
        for (int depth = 1; depth <= settings.max_depth; ++depth) {
            std::optional<double> best;
            std::size_t best_index = 0;
            for (std::size_t i = 0; i < actions.size(); ++i) {
                if (!meter.spend())
                    break;
                const State child = model_.apply(root, actions[i]);
                const auto value = node_value(child, depth - 1, meter);
                if (!value.has_value())
                    break;
                const double score = detail::from_view_of(model_, root, child, *value);
                if (!best.has_value() || score > *best) {
                    best = score;
                    best_index = i;
                }
            }
            if (meter.stop().has_value()) {
                report.stop_reason = *meter.stop();
                break;
            }
            report.best_action = actions[best_index];
            report.score = *best;
            report.depth_reached = depth;
        }
        report.nodes = meter.used();
        report.completion_ratio = static_cast<double>(report.depth_reached) / static_cast<double>(settings.max_depth);
        return report;
    }

  private:
    // {
    //   責務: [node_value: 状態の手番側の期待値を求める],
    //   処理: [1: 終局ならその値] [2: chance node なら確率の加重平均] [3: 深さ0なら静的評価] [4: それ以外は子の最大値],
    //   引数: [state: 状態] [depth: 残りの指し手の深さ] [meter: 予算],
    //   戻り値: [value: 期待値。上限に達したら空],
    //   エラー: [確率が不正、chance node の連続、合法手が無い非終局なら invalid_argument]
    // }
    [[nodiscard]] std::optional<double> node_value(const State& state, int depth, detail::BudgetMeter& meter) const {
        if (const auto terminal = model_.terminal_value(state))
            return terminal;
        const auto outcomes = model_.chance_outcomes(state);
        if (!outcomes.empty()) {
            double total = 0.0;
            double expected = 0.0;
            for (const auto& outcome : outcomes) {
                if (!(outcome.probability > 0.0) || !std::isfinite(outcome.probability))
                    throw std::invalid_argument("chance probability must be positive and finite");
                if (!model_.chance_outcomes(outcome.state).empty())
                    throw std::invalid_argument("consecutive chance nodes are not supported");
                if (!meter.spend())
                    return std::nullopt;
                const auto value = node_value(outcome.state, depth, meter);
                if (!value.has_value())
                    return std::nullopt;
                total += outcome.probability;
                expected += outcome.probability * detail::from_view_of(model_, state, outcome.state, *value);
            }
            if (std::abs(total - 1.0) > 1e-9)
                throw std::invalid_argument("chance probabilities must sum to 1");
            return expected;
        }
        if (depth == 0)
            return model_.evaluate(state);
        std::optional<double> best;
        for (const auto& action : model_.legal_actions(state)) {
            if (!meter.spend())
                return std::nullopt;
            const State child = model_.apply(state, action);
            const auto value = node_value(child, depth - 1, meter);
            if (!value.has_value())
                return std::nullopt;
            const double score = detail::from_view_of(model_, state, child, *value);
            best = best.has_value() ? std::max(*best, score) : score;
        }
        if (!best.has_value())
            throw std::invalid_argument("non-terminal state must have a legal action");
        return best;
    }

    const GameModel<State, Action>& model_;
};

} // namespace kadoka::search_family
