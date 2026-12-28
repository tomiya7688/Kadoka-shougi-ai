#pragma once

// {
//   責務: [BeamSearcher: 静的評価の上位だけを残す探索を Searcher v1 の契約で提供する],
//   依存: [search_support.hpp]
// }

#include "kadoka/search_family/detail/search_support.hpp"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::search_family {

// {
//   責務: [BeamSearcher: 1人ゲームは深さごとの Beam Search、2人ゲームは各 node の上位 width 手だけを読む negamax を行う],
//   処理: [1: GameModel::single_agent で方式を分ける] [2: 静的評価の高い順に width 個を残す] [3: 同点は生成順を保つ],
//   フィールド: [model_: ゲーム境界（参照）] [width_: 残す数（1以上）],
//   補足: [2人ゲームで深さごとに全体の上位を残すと、相手が自分に協力する前提になるため、node ごとに絞る。chance node は非対応（Expectimax を使う）]
// }
template <class State, class Action> class BeamSearcher final : public Searcher<State, Action> {
  public:
    // {
    //   責務: [BeamSearcher: ゲーム境界と幅を指定して作る],
    //   引数: [model: ゲーム境界（探索器の寿命の間は生存していること）] [width: 残す数（1以上）],
    //   戻り値: [searcher: 作った探索器],
    //   エラー: [width が0なら invalid_argument]
    // }
    BeamSearcher(const GameModel<State, Action>& model, std::size_t width) : model_(model), width_(width) {
        if (width_ == 0)
            throw std::invalid_argument("beam width must be 1 or more");
    }

    // {
    //   責務: [family: 方式を返す],
    //   戻り値: [family: SearchFamily::BeamBestFirst]
    // }
    [[nodiscard]] SearchFamily family() const override {
        return SearchFamily::BeamBestFirst;
    }

    // {
    //   責務: [name: 表示名を返す],
    //   戻り値: [name: "beam"]
    // }
    [[nodiscard]] std::string name() const override {
        return "beam";
    }

    // {
    //   責務: [search: 幅を絞った探索で指す手を選ぶ],
    //   処理: [1: 根を検査する] [2: 1人ゲームか2人ゲームかで探索を分ける] [3: 完了率を計算する],
    //   引数: [root: 根の状態] [settings: 共通設定（family は BeamBestFirst）],
    //   戻り値: [report: 結果。深さ1が完了しなければ最初の合法手と depth_reached 0。confidence は空],
    //   エラー: [方式の不一致、値域外、chance node なら invalid_argument]
    // }
    [[nodiscard]] SearchReport<Action> search(const State& root, const SearchSettings& settings) const override {
        const auto actions = detail::root_actions(model_, root, settings, SearchFamily::BeamBestFirst);
        SearchReport<Action> report;
        if (actions.empty())
            return report;
        report.best_action = actions.front();
        report.stop_reason = StopReason::Completed;

        detail::BudgetMeter meter(settings.budget);
        if (model_.single_agent())
            level_search(root, actions, settings.max_depth, meter, report);
        else
            narrow_search(root, settings.max_depth, meter, report);
        if (meter.stop().has_value())
            report.stop_reason = *meter.stop();
        report.nodes = meter.used();
        report.completion_ratio = static_cast<double>(report.depth_reached) / static_cast<double>(settings.max_depth);
        return report;
    }

  private:
    // {
    //   責務: [Candidate: 展開した1つの候補を保持する],
    //   フィールド: [state: 状態] [action: 親での手] [value: 親の手番側の静的評価] [terminal: 終局か]
    // }
    struct Candidate {
        State state;
        Action action;
        double value;
        bool terminal;
    };

    // {
    //   責務: [expand: 状態の子を全て作り、親の手番側の値を付けて out に足す],
    //   引数: [state: 親の状態] [out: 追加先] [meter: 予算],
    //   戻り値: [ok: 全て作れたら true。上限に達したら false],
    //   エラー: [chance node または合法手の無い非終局なら invalid_argument]
    // }
    [[nodiscard]] bool expand(const State& state, std::vector<Candidate>& out, detail::BudgetMeter& meter) const {
        const auto actions = model_.legal_actions(state);
        if (actions.empty())
            throw std::invalid_argument("non-terminal state must have a legal action");
        for (const auto& action : actions) {
            if (!meter.spend())
                return false;
            State child = model_.apply(state, action);
            if (!model_.chance_outcomes(child).empty())
                throw std::invalid_argument("BeamSearcher does not support chance nodes");
            const auto terminal = model_.terminal_value(child);
            const double raw = terminal.has_value() ? *terminal : model_.evaluate(child);
            const double value = detail::from_view_of(model_, state, child, raw);
            out.push_back(Candidate{std::move(child), action, value, terminal.has_value()});
        }
        return true;
    }

    // {
    //   責務: [prune: 値の高い順に width 個だけを残す（同点は元の順）],
    //   引数: [candidates: 候補],
    //   戻り値: [],
    //   副作用: [candidates を並べ替えて切り詰める]
    // }
    void prune(std::vector<Candidate>& candidates) const {
        std::stable_sort(candidates.begin(), candidates.end(),
                         [](const Candidate& a, const Candidate& b) { return a.value > b.value; });
        if (candidates.size() > width_)
            candidates.erase(candidates.begin() + static_cast<std::ptrdiff_t>(width_), candidates.end());
    }

    // {
    //   責務: [level_search: 1人ゲームで、深さごとに全体の上位 width 個を残す Beam Search を行う],
    //   処理: [1: 終局の候補は持ち越し、他は展開する] [2: 上位を残し、先頭の最初の手を採る],
    //   引数: [root: 根] [actions: 根の合法手] [max_depth: 最大の深さ] [meter: 予算] [report: 結果の書き込み先],
    //   戻り値: [],
    //   副作用: [meter と report が変わる]
    // }
    void level_search(const State& root, const std::vector<Action>& actions, int max_depth, detail::BudgetMeter& meter,
                      SearchReport<Action>& report) const {
        std::vector<Candidate> frontier{Candidate{root, actions.front(), 0.0, false}};
        for (int depth = 1; depth <= max_depth; ++depth) {
            std::vector<Candidate> next;
            for (const auto& node : frontier) {
                if (node.terminal) {
                    next.push_back(node);
                    continue;
                }
                const std::size_t first = next.size();
                if (!expand(node.state, next, meter))
                    return;
                if (depth > 1)
                    for (std::size_t i = first; i < next.size(); ++i)
                        next[i].action = node.action;
            }
            prune(next);
            frontier = std::move(next);
            report.best_action = frontier.front().action;
            report.score = frontier.front().value;
            report.depth_reached = depth;
        }
    }

    // {
    //   責務: [narrow_value: 上位 width 手だけを読む negamax で、状態の手番側の値を求める],
    //   引数: [state: 非終局の状態] [depth: 残りの深さ（1以上）] [meter: 予算] [best_action: 最善の手の書き込み先（不要なら nullptr）],
    //   戻り値: [value: 値。上限に達したら空],
    //   副作用: [meter と best_action が変わる]
    // }
    [[nodiscard]] std::optional<double> narrow_value(const State& state, int depth, detail::BudgetMeter& meter,
                                                     std::optional<Action>* best_action) const {
        std::vector<Candidate> children;
        if (!expand(state, children, meter))
            return std::nullopt;
        prune(children);
        std::optional<double> best;
        for (const auto& child : children) {
            double score = child.value;
            if (depth > 1 && !child.terminal) {
                const auto value = narrow_value(child.state, depth - 1, meter, nullptr);
                if (!value.has_value())
                    return std::nullopt;
                score = detail::from_view_of(model_, state, child.state, *value);
            }
            if (!best.has_value() || score > *best) {
                best = score;
                if (best_action != nullptr)
                    *best_action = child.action;
            }
        }
        return best;
    }

    // {
    //   責務: [narrow_search: 2人ゲームで、幅を絞った negamax を反復深化する],
    //   引数: [root: 根] [max_depth: 最大の深さ] [meter: 予算] [report: 結果の書き込み先],
    //   戻り値: [],
    //   副作用: [meter と report が変わる]
    // }
    void narrow_search(const State& root, int max_depth, detail::BudgetMeter& meter,
                       SearchReport<Action>& report) const {
        for (int depth = 1; depth <= max_depth; ++depth) {
            std::optional<Action> best_action;
            const auto value = narrow_value(root, depth, meter, &best_action);
            if (!value.has_value())
                return;
            report.best_action = best_action;
            report.score = *value;
            report.depth_reached = depth;
        }
    }

    const GameModel<State, Action>& model_;
    std::size_t width_;
};

} // namespace kadoka::search_family
