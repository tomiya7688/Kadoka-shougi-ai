#pragma once

// {
//   責務: [MCTS・Expectimax・Beam が共有する予算の管理、符号の変換、根の検査を提供する],
//   依存: [searcher.hpp] [game_model.hpp]
// }

#include "kadoka/search_family/game_model.hpp"
#include "kadoka/search_family/searcher.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace kadoka::search_family::detail {

// {
//   責務: [BudgetMeter: ノード上限と時間上限を数え、超えたら理由を記録する],
//   フィールド: [budget_: 上限] [start_: 開始時刻] [used_: 使ったノード数] [stop_: 止まった理由（止まっていなければ空）]
// }
class BudgetMeter {
  public:
    // {
    //   責務: [BudgetMeter: 上限を受け取り、計測を始める],
    //   引数: [budget: 計算量の上限],
    //   戻り値: [meter: 作った計測器],
    //   副作用: [現在時刻を読む]
    // }
    explicit BudgetMeter(const ComputeBudget& budget) : budget_(budget), start_(std::chrono::steady_clock::now()) {}

    // {
    //   責務: [spend: 1ノード分を使う],
    //   処理: [1: ノード上限を確かめる] [2: 時間上限を確かめる] [3: 使った数を増やす],
    //   引数: [なし],
    //   戻り値: [ok: 使えたら true。上限に達していれば false],
    //   副作用: [used_ または stop_ が変わる。時刻を読む]
    // }
    [[nodiscard]] bool spend() {
        if (used_ >= static_cast<std::uint64_t>(budget_.node_limit)) {
            stop_ = StopReason::NodeLimit;
            return false;
        }
        if (budget_.time_limit_ms.has_value() &&
            std::chrono::steady_clock::now() - start_ >= std::chrono::milliseconds(*budget_.time_limit_ms)) {
            stop_ = StopReason::TimeLimit;
            return false;
        }
        ++used_;
        return true;
    }

    // {
    //   責務: [used: 使ったノード数を返す],
    //   戻り値: [used: ノード数]
    // }
    [[nodiscard]] std::uint64_t used() const {
        return used_;
    }

    // {
    //   責務: [stop: 上限で止まった理由を返す],
    //   戻り値: [reason: 止まった理由。止まっていなければ空]
    // }
    [[nodiscard]] std::optional<StopReason> stop() const {
        return stop_;
    }

  private:
    ComputeBudget budget_;
    std::chrono::steady_clock::time_point start_;
    std::uint64_t used_ = 0;
    std::optional<StopReason> stop_{};
};

// {
//   責務: [from_view_of: 子の手番側の値を、親の手番側の値に変換する],
//   引数: [model: ゲーム境界] [parent: 親の状態] [child: 子の状態] [value: 子の手番側の値],
//   戻り値: [value: 親の手番側の値（手番が同じならそのまま、違えば符号を反転）],
//   副作用: [なし]
// }
template <class State, class Action>
[[nodiscard]] double from_view_of(const GameModel<State, Action>& model, const State& parent, const State& child,
                                  double value) {
    return model.to_move(parent) == model.to_move(child) ? value : -value;
}

// {
//   責務: [root_actions: 共通の前提を検査し、根の合法手を返す],
//   処理: [1: 設定の方式と値域を検査する] [2: 根が chance node なら拒否する] [3: 終局なら空を返す],
//   引数: [model: ゲーム境界] [root: 根の状態] [settings: 共通設定] [family: 探索器の方式],
//   戻り値: [actions: 根の合法手（指す手が無ければ空）],
//   エラー: [方式の不一致、値域外、根が chance node なら invalid_argument]
// }
template <class State, class Action>
[[nodiscard]] std::vector<Action> root_actions(const GameModel<State, Action>& model, const State& root,
                                               const SearchSettings& settings, SearchFamily family) {
    validate_settings(settings);
    if (settings.family != family)
        throw std::invalid_argument("search family mismatch");
    if (!model.chance_outcomes(root).empty())
        throw std::invalid_argument("root must not be a chance node");
    if (model.terminal_value(root).has_value())
        return {};
    return model.legal_actions(root);
}

} // namespace kadoka::search_family::detail
