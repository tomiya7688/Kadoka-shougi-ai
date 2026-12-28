#include "kadoka/search_family/shogi_game_model.hpp"

#include "kadoka/movegen.hpp"

namespace kadoka::search_family {

// {
//   責務: [ShogiGameModel: 評価関数を参照して作る],
//   引数: [evaluator: 評価関数],
//   戻り値: [model: 作ったモデル]
// }
ShogiGameModel::ShogiGameModel(const alpha_beta::Evaluator& evaluator) : evaluator_(evaluator) {}

// {
//   責務: [legal_actions: 局面の合法手を返す],
//   引数: [state: 局面],
//   戻り値: [actions: 合法手]
// }
std::vector<shogi::Move> ShogiGameModel::legal_actions(const shogi::Position& state) const {
    return shogi::generate_legal_moves(state);
}

// {
//   責務: [apply: 手を指した局面を返す],
//   引数: [state: 局面] [action: 合法手],
//   戻り値: [next: 次の局面]
// }
shogi::Position ShogiGameModel::apply(const shogi::Position& state, const shogi::Move& action) const {
    return state.after_move(action);
}

// {
//   責務: [to_move: 手番の番号を返す],
//   引数: [state: 局面],
//   戻り値: [player: 先手0、後手1]
// }
int ShogiGameModel::to_move(const shogi::Position& state) const {
    return state.side_to_move() == shogi::Color::Black ? 0 : 1;
}

// {
//   責務: [terminal_value: 合法手が無ければ手番側の負けの値を返す],
//   引数: [state: 局面],
//   戻り値: [value: -kMateScore。終局でなければ空]
// }
std::optional<double> ShogiGameModel::terminal_value(const shogi::Position& state) const {
    if (shogi::generate_legal_moves(state).empty())
        return -static_cast<double>(alpha_beta::kMateScore);
    return std::nullopt;
}

// {
//   責務: [evaluate: 評価関数の値を返す],
//   引数: [state: 局面],
//   戻り値: [value: 手番側の視点の評価値]
// }
double ShogiGameModel::evaluate(const shogi::Position& state) const {
    return static_cast<double>(evaluator_.evaluate(state));
}

} // namespace kadoka::search_family
