#include "kadoka/tetris/tetris_dynamics.hpp"

namespace kadoka::tetris {

TetrisTransition simulator_dynamics(const TetrisState& state, const Placement& placement) {
    /* 終局済みの盤面は吸収状態として扱う。apply_placement は終局後の呼び出しを拒否するため、ここで先に返す */
    if (state.game_over) {
        return TetrisTransition{state, kadoka::world_model::ModelStep{0.0, 0.0}};
    }

    /* 元の盤面を変えないよう複製してから、実シミュレータで1手進める */
    TetrisTransition transition{state, kadoka::world_model::ModelStep{0.0, 1.0}};
    const StepResult result = apply_placement(transition.next_state, placement);
    transition.step.reward = static_cast<double>(result.lines_cleared);
    transition.step.continue_probability = result.game_over ? 0.0 : 1.0;
    return transition;
}

} /* namespace kadoka::tetris */
