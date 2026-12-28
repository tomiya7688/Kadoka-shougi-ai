#pragma once

// {
//   責務: [ShogiGameModel: 将棋の局面と合法手生成を GameModel に接続する],
//   依存: [kadoka_shogi_core] [kadoka_shogi_alpha_beta（Evaluator）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/search_family/game_model.hpp"
#include "kadoka/types.hpp"

#include <optional>
#include <vector>

namespace kadoka::search_family {

// {
//   責務: [ShogiGameModel: MCTS・Expectimax・Beam を将棋で動かすためのゲーム境界],
//   フィールド: [evaluator_: 静的評価（αβ探索と同じ評価関数の境界）],
//   補足: [終局は合法手が無い局面（詰み）だけ。千日手と入玉宣言は局面の履歴が要るため扱わない（#208）]
// }
class ShogiGameModel final : public GameModel<shogi::Position, shogi::Move> {
  public:
    // {
    //   責務: [ShogiGameModel: 評価関数を参照して作る],
    //   引数: [evaluator: 評価関数（このモデルの寿命の間は生存していること）],
    //   戻り値: [model: 作ったモデル]
    // }
    explicit ShogiGameModel(const alpha_beta::Evaluator& evaluator);

    // {
    //   責務: [legal_actions: 局面の合法手を返す],
    //   引数: [state: 局面],
    //   戻り値: [actions: 合法手]
    // }
    [[nodiscard]] std::vector<shogi::Move> legal_actions(const shogi::Position& state) const override;

    // {
    //   責務: [apply: 手を指した局面を返す],
    //   引数: [state: 局面] [action: 合法手],
    //   戻り値: [next: 次の局面]
    // }
    [[nodiscard]] shogi::Position apply(const shogi::Position& state, const shogi::Move& action) const override;

    // {
    //   責務: [to_move: 手番の番号を返す],
    //   引数: [state: 局面],
    //   戻り値: [player: 先手0、後手1]
    // }
    [[nodiscard]] int to_move(const shogi::Position& state) const override;

    // {
    //   責務: [terminal_value: 合法手が無ければ手番側の負けの値を返す],
    //   引数: [state: 局面],
    //   戻り値: [value: -kMateScore。終局でなければ空]
    // }
    [[nodiscard]] std::optional<double> terminal_value(const shogi::Position& state) const override;

    // {
    //   責務: [evaluate: 評価関数の値を返す],
    //   引数: [state: 局面],
    //   戻り値: [value: 手番側の視点の評価値]
    // }
    [[nodiscard]] double evaluate(const shogi::Position& state) const override;

  private:
    const alpha_beta::Evaluator& evaluator_;
};

} // namespace kadoka::search_family
