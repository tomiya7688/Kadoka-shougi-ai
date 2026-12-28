#pragma once

// {
//   責務: [ゲームに依存しない探索（MCTS・Expectimax・Beam）が使う最小のゲーム境界 GameModel を提供する],
//   依存: [標準ライブラリのみ],
//   補足: [#208（共通 Game Adapter 契約）が未完了のため、探索に必要な操作だけを定める。隠れ情報・観測は対象外（#208）]
// }

#include <optional>
#include <vector>

namespace kadoka::search_family {

// {
//   責務: [ChanceOutcome: chance node の1つの結果（起こる確率と次の状態）を保持する],
//   フィールド: [probability: 確率（正の有限値。同じ node の合計は1）] [state: 結果の状態（chance node でないこと）]
// }
template <class State> struct ChanceOutcome {
    double probability = 0.0;
    State state;
};

// {
//   責務: [GameModel: 探索が使うゲーム固有の操作の境界。評価値はすべて、その状態の手番側の視点で返す],
//   処理: [1: 合法手と状態遷移を返す] [2: 終局と静的評価を返す] [3: 確率事象がある場合は結果の一覧を返す],
//   補足: [手番が変わる遷移では、探索側が評価値の符号を反転する（2人零和）]
// }
template <class State, class Action> class GameModel {
  public:
    // {
    //   責務: [~GameModel: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~GameModel() = default;

    // {
    //   責務: [legal_actions: 状態の合法手を決まった順で返す],
    //   引数: [state: 状態],
    //   戻り値: [actions: 合法手。終局でも chance node でもない状態では1つ以上],
    //   副作用: [なし]
    // }
    [[nodiscard]] virtual std::vector<Action> legal_actions(const State& state) const = 0;

    // {
    //   責務: [apply: 合法手を適用した次の状態を返す],
    //   引数: [state: 適用前の状態] [action: 合法手],
    //   戻り値: [next: 適用後の状態],
    //   副作用: [なし]
    // }
    [[nodiscard]] virtual State apply(const State& state, const Action& action) const = 0;

    // {
    //   責務: [to_move: 状態の手番の番号を返す],
    //   引数: [state: 状態],
    //   戻り値: [player: 手番の番号（同じ番号は同じプレイヤー）],
    //   副作用: [なし]
    // }
    [[nodiscard]] virtual int to_move(const State& state) const = 0;

    // {
    //   責務: [terminal_value: 終局なら手番側の視点の値を返す],
    //   引数: [state: 状態],
    //   戻り値: [value: 終局の値。終局でなければ空],
    //   副作用: [なし]
    // }
    [[nodiscard]] virtual std::optional<double> terminal_value(const State& state) const = 0;

    // {
    //   責務: [evaluate: 終局でない状態を手番側の視点で静的に評価する],
    //   引数: [state: 状態],
    //   戻り値: [value: 有限の評価値（大きいほど手番側に有利）],
    //   副作用: [なし]
    // }
    [[nodiscard]] virtual double evaluate(const State& state) const = 0;

    // {
    //   責務: [chance_outcomes: 状態が chance node なら結果の一覧を返す],
    //   引数: [state: 状態],
    //   戻り値: [outcomes: 結果の一覧。chance node でなければ空（既定）],
    //   副作用: [なし]
    // }
    [[nodiscard]] virtual std::vector<ChanceOutcome<State>> chance_outcomes(const State& state) const {
        static_cast<void>(state);
        return {};
    }

    // {
    //   責務: [single_agent: 相手のいないゲーム（落ち物など）かを返す],
    //   引数: [なし],
    //   戻り値: [single: 1人ゲームなら true（既定は false）],
    //   副作用: [なし]
    // }
    [[nodiscard]] virtual bool single_agent() const {
        return false;
    }
};

} // namespace kadoka::search_family
