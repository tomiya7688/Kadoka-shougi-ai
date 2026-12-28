#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/game_ai/shogi_adapter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::game_ai {

/* {
  "責務": "ShogiStrategyEngine: 将棋の Strategy を既存の Engine として使えるようにする",
  "フィールド": ["strategy_: 順位表を作る Strategy（借用）", "name_: Engine の名前", "game_: 将棋の Adapter"],
  "補足": "depth_limit は ComputeBudget に項目がないため渡らない。Strategy の寿命は呼び出し側が保証する"
}
*/
template <typename S>
    requires Strategy<S, ShogiAdapter>
class ShogiStrategyEngine : public shogi::Engine {
  public:
    /* {
      "責務": "ShogiStrategyEngine: Strategy と名前を受け取る",
      "処理": ["1: 参照と名前を保持する"],
      "引数": ["strategy: 順位表を作る方式", "name: Engine の名前"],
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    ShogiStrategyEngine(S& strategy, std::string name) : strategy_(strategy), name_(std::move(name)) {}

    /* {
      "責務": "name: Engine の名前を返す",
      "処理": ["1: name_ を返す"],
      "引数": [],
      "戻り値": "名前",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::string name() const override {
        return name_;
    }

    /* {
      "責務": "history_aware: 履歴を使うことを返す",
      "処理": ["1: true を返す"],
      "引数": [],
      "戻り値": "true",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] bool history_aware() const override {
        return true;
    }

    /* {
      "責務": "search: 現在局面だけの履歴で手を選ぶ",
      "処理": ["1: 局面 1 件の状態を作り decide を呼ぶ"],
      "引数": ["position: 局面", "limits: 探索の制限"],
      "戻り値": "選んだ手",
      "副作用": "strategy_ の内部状態が進むことがある",
      "エラー": "順位表が契約違反なら std::logic_error"
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override {
        return decide(ShogiAdapter::State{{position}}, limits);
    }

    /* {
      "責務": "search: 対局の履歴を Adapter へ渡して手を選ぶ",
      "処理": ["1: 履歴が空、または末尾が局面と違えば例外", "2: 履歴を複写して decide を呼ぶ"],
      "引数": ["request: 局面、制限、履歴"],
      "戻り値": "選んだ手",
      "副作用": "strategy_ の内部状態が進むことがある",
      "エラー": "履歴の不一致は std::invalid_argument、順位表が契約違反なら std::logic_error"
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override {
        const auto& positions = request.history.positions;
        if (positions.empty() || !shogi::detail::same_position(positions.back(), request.position))
            throw std::invalid_argument("履歴の末尾が探索対象の局面と一致しません");
        return decide(ShogiAdapter::State{{positions.begin(), positions.end()}}, request.limits);
    }

  private:
    /* {
      "責務": "decide: 合法手を Strategy に順位付けさせ、SearchResult にする",
      "処理": [
        "1: 合法手がなければ Resign を返す",
        "2: 時間とノードの制限を ComputeBudget にする（負の時間は 0）",
        "3: rank の結果を検査し、先頭の手を返す",
        "4: score は四捨五入し、int32 の範囲に収めて score_cp にする"
      ],
      "引数": ["state: 状態", "limits: 探索の制限"],
      "戻り値": "SearchResult",
      "副作用": "strategy_ の内部状態が進むことがある",
      "エラー": "順位表が契約違反なら std::logic_error"
    }
    */
    [[nodiscard]] shogi::SearchResult decide(const ShogiAdapter::State& state, const shogi::SearchLimits& limits) {
        shogi::SearchResult result;
        const std::vector<ShogiAction> actions = game_.legal_actions(state);
        if (actions.empty()) {
            result.action = shogi::EngineAction::Resign;
            return result;
        }
        ComputeBudget budget;
        if (limits.time_limit)
            budget.time_limit_ms = static_cast<std::uint64_t>(std::max<std::int64_t>(0, limits.time_limit->count()));
        budget.node_limit = limits.node_limit;
        const auto ranked = strategy_.rank(game_.observe(state, 0), actions, budget);
        validate_ranking(actions, ranked);
        result.best_move = ranked.front().action.move;
        const double low = std::numeric_limits<std::int32_t>::min();
        const double high = std::numeric_limits<std::int32_t>::max();
        result.score_cp = static_cast<std::int32_t>(std::clamp(std::round(ranked.front().score), low, high));
        return result;
    }

    S& strategy_;
    std::string name_;
    ShogiAdapter game_{};
};

} /* namespace kadoka::game_ai */
