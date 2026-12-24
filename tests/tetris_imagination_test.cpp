#include "kadoka/tetris/tetris_dynamics.hpp"
#include "kadoka/tetris/tetris_rollout.hpp"
#include "kadoka/tetris/tetris_state.hpp"
#include "kadoka/world_model/imagination.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace {

using kadoka::tetris::apply_placement;
using kadoka::tetris::BoardFeatures;
using kadoka::tetris::EvaluationWeights;
using kadoka::tetris::extract_features;
using kadoka::tetris::legal_placements;
using kadoka::tetris::make_initial_state;
using kadoka::tetris::piece_cells;
using kadoka::tetris::PieceKind;
using kadoka::tetris::Placement;
using kadoka::tetris::run_real_rollout;
using kadoka::tetris::simulator_dynamics;
using kadoka::tetris::TetrisState;
using kadoka::world_model::imagine_rollout;

/*
{
  "責務": { "expect": "成立を期待する条件が偽なら、テストを失敗させる" },
  "引数": {
    "condition": "成立を期待する条件",
    "message": "失敗時に表示する理由"
  },
  "処理": ["条件が偽なら std::runtime_error を送出する"],
  "戻り値": { "なし": "戻り値は無い" }
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "expect_throws_invalid": "処理が std::invalid_argument を送出することを確かめる" },
  "引数": { "action": "実行する処理" },
  "処理": ["処理を実行し、std::invalid_argument が出なければテストを失敗させる"],
  "戻り値": { "なし": "戻り値は無い" }
}
*/
template <typename Action> void expect_throws_invalid(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "test_piece_shapes": "7種の piece の回転後の形と、同じ形の回転の統合を検証する" },
  "処理": [
    "各回転の4マスが最小0の座標に揃うことを調べる",
    "O は回転で同じ形になるため、置き方は9通りになることを調べる",
    "T は4回転すべて異なるため、幅3の向きが2通り（各8列）と幅2の向きが2通り（各9列）で空盤面は34通りになることを調べる"
  ],
  "引数": {},
  "戻り値": { "なし": "戻り値は無い" }
}
*/
void test_piece_shapes() {
    for (int kind = 0; kind < 7; ++kind) {
        for (int rotation = 0; rotation < 4; ++rotation) {
            const auto cells = piece_cells(static_cast<PieceKind>(kind), rotation);
            int min_x = cells[0].x;
            int min_y = cells[0].y;
            for (const auto& c : cells) {
                min_x = std::min(min_x, c.x);
                min_y = std::min(min_y, c.y);
            }
            expect(min_x == 0 && min_y == 0, "回転後の形は最小座標 0 に揃うこと");
        }
    }
    expect_throws_invalid([] { piece_cells(PieceKind::T, 4); }, "回転 4 は範囲外であること");

    /* 空盤面の置き方の数を、形の幅から数える */
    const TetrisState empty = make_initial_state(1, 0);
    TetrisState o_state = empty;
    o_state.queue = {PieceKind::O};
    expect(legal_placements(o_state).size() == 9, "O の置き方は空盤面で9通りであること");

    TetrisState t_state = empty;
    t_state.queue = {PieceKind::T};
    expect(legal_placements(t_state).size() == 34, "T の置き方は空盤面で34通りであること");

    TetrisState i_state = empty;
    i_state.queue = {PieceKind::I};
    expect(legal_placements(i_state).size() == 17, "I の置き方は空盤面で17通りであること");
}

/*
{
  "責務": { "test_hard_drop_and_clear": "hard drop の落下先と、埋まった行の消去と詰めを検証する" },
  "処理": [
    "O を左端に置くと、最下の2行の左2マスが埋まることを調べる",
    "最下行の残りを I で埋めると、1行消えて上の行が下へ詰まることを調べる"
  ],
  "引数": {},
  "戻り値": { "なし": "戻り値は無い" }
}
*/
void test_hard_drop_and_clear() {
    TetrisState state = make_initial_state(3, 2);
    state.queue = {PieceKind::O, PieceKind::I, PieceKind::I};
    const auto result = apply_placement(state, Placement{0, 0});
    expect(result.lines_cleared == 0 && !result.game_over, "空盤面に O を置いても行は消えないこと");
    expect(state.rows[0] == 0b11 && state.rows[1] == 0b11, "O は最下の2行の左2マスに落ちること");
    expect(state.queue.size() >= 3, "先読みは置いた後も現在の piece と先読みの数を保つこと");

    /* 最下行の右6マスを埋め、左4マスを I で埋めると1行消える */
    TetrisState clear = make_initial_state(3, 0);
    clear.queue = {PieceKind::I};
    clear.rows[0] = 0b1111110000;
    clear.rows[1] = 0b1111110000;
    const auto cleared = apply_placement(clear, Placement{0, 0});
    expect(cleared.lines_cleared == 1, "I で最下行が埋まり1行消えること");
    expect(clear.rows[0] == 0b1111110000, "上の行が最下行へ詰まること");
    expect(clear.rows[1] == 0, "詰めた後の上の行は空になること");
    expect(clear.lines_cleared == 1, "累計の消去行数が増えること");
}

/*
{
  "責務": { "test_features": "高さ・穴・凹凸の数え方を、既知の盤面で検証する" },
  "処理": [
    "0行目が空で1行目だけ埋まる列は、穴を1つ持つことを調べる",
    "合計高さ・最大高さ・凹凸を既知の値と比べる"
  ],
  "引数": {},
  "戻り値": { "なし": "戻り値は無い" }
}
*/
void test_features() {
    TetrisState state = make_initial_state(5, 0);
    state.rows[1] = 0b1;
    const BoardFeatures features = extract_features(state);
    expect(features.holes == 1, "下が空いた列の空マスは穴として1つ数えること");
    expect(features.aggregate_height == 2, "列0の高さは2で、合計高さも2になること");
    expect(features.max_height == 2, "最大高さは2になること");
    expect(features.bumpiness == 2, "列0と列1の高さの差は2で、凹凸は2になること");
}

/*
{
  "責務": { "test_seeded_bag": "seed が同じなら piece 列が同じで、7-bag が7種を1周ずつ含むことを検証する" },
  "処理": [
    "同じ seed と先読み数で作った2つの queue が一致することを調べる",
    "最初の7個が7種すべてを1つずつ含むことを調べる"
  ],
  "引数": {},
  "戻り値": { "なし": "戻り値は無い" }
}
*/
void test_seeded_bag() {
    const TetrisState a = make_initial_state(42, 6);
    const TetrisState b = make_initial_state(42, 6);
    expect(a.queue == b.queue, "同じ seed の piece 列は一致すること");
    expect(a.queue.size() == 7, "先読み6個なら queue は7個であること");

    std::set<int> kinds;
    for (std::size_t i = 0; i < 7; ++i) {
        kinds.insert(static_cast<int>(a.queue[i]));
    }
    expect(kinds.size() == 7, "最初の7個は7種すべてを1つずつ含むこと");
}

/*
{
  "責務": { "test_game_over": "次の piece を出せない時に終局になり、終局後は置けないことを検証する" },
  "処理": [
    "次の piece の出現位置に既存の埋まったマスを置く",
    "置いた後に game_over になることを調べる",
    "終局後の apply_placement が拒否することを調べる"
  ],
  "引数": {},
  "戻り値": { "なし": "戻り値は無い" }
}
*/
void test_game_over() {
    TetrisState state = make_initial_state(9, 1);
    /* 次の O の出現位置（x=4 から2マス、y=18 から2マス）の1マスを埋める */
    state.rows[19] = static_cast<std::uint16_t>(1u << 4);
    state.queue = {PieceKind::O, PieceKind::O};
    const auto result = apply_placement(state, Placement{0, 0});
    expect(result.game_over && state.game_over, "次の piece が出せなければ終局になること");
    expect(legal_placements(state).empty(), "終局後は置ける手が無いこと");
    expect_throws_invalid([&state] { apply_placement(state, Placement{0, 0}); },
                          "終局後の apply_placement は拒否されること");
}

/*
{
  "責務": { "test_rejected_placement": "範囲外や上端に置けない手は拒否され、盤面が変わらないことを検証する" },
  "処理": [
    "幅2の O を列9に置くと拒否されることを調べる",
    "拒否された後に盤面と queue が変わらないことを調べる"
  ],
  "引数": {},
  "戻り値": { "なし": "戻り値は無い" }
}
*/
void test_rejected_placement() {
    TetrisState state = make_initial_state(11, 2);
    state.queue = {PieceKind::O, PieceKind::I, PieceKind::T};
    const TetrisState before = state;
    expect_throws_invalid([&state] { apply_placement(state, Placement{0, 9}); }, "幅を超える列は拒否されること");
    expect(state.rows == before.rows && state.queue == before.queue, "拒否された手で盤面と queue が変わらないこと");
}

/*
{
  "責務": { "test_real_rollout": "real rollout が決定的で、費用（シミュレータの呼び出し数）を正しく数えることを検証する" },
  "処理": [
    "同じ開始盤面と重みで2回走らせ、結果が一致することを調べる",
    "real_steps が置いた手数以上であることを調べる",
    "depth 0 では何もせず、開始盤面も変わらないことを調べる"
  ],
  "引数": {},
  "戻り値": { "なし": "戻り値は無い" }
}
*/
void test_real_rollout() {
    const TetrisState start = make_initial_state(7, 6);
    const EvaluationWeights weights;
    const auto first = run_real_rollout(start, 5, weights);
    const auto second = run_real_rollout(start, 5, weights);
    expect(first.steps == 5 && !first.game_over, "空盤面から5手は進むこと");
    expect(first.real_steps >= first.steps, "費用は置いた手数以上であること");
    expect(first.total_lines == second.total_lines && first.real_steps == second.real_steps &&
               first.final_state.rows == second.final_state.rows,
           "同じ入力の rollout は決定的であること");

    const auto none = run_real_rollout(start, 0, weights);
    expect(none.steps == 0 && none.real_steps == 0, "depth 0 では費用が0であること");
    expect(start.queue.size() == 7, "rollout は開始盤面を変えないこと");
}

/*
{
  "責務": { "test_simulator_dynamics": "既知の Tetris シミュレータを想像ロールアウトの動力学として使う時の報酬・継続確率・吸収状態・拒否を検証する" },
  "処理": [
    "空盤面で置いた時、報酬0・継続1・元の盤面不変を調べる",
    "行が消える手で報酬が消した行数になることを調べる",
    "合法でない手は std::invalid_argument で拒否されることを調べる",
    "終局済みの盤面は吸収状態（報酬0・継続0・盤面不変）になることを調べる",
    "imagine_rollout に組み込み、報酬の合計が最終盤面の消去行数と一致することを調べる"
  ],
  "引数": {},
  "戻り値": { "なし": "戻り値は無い" }
}
*/
void test_simulator_dynamics() {
    TetrisState empty = make_initial_state(3, 0);
    empty.queue = {PieceKind::I};
    const auto placed = simulator_dynamics(empty, Placement{0, 0});
    expect(placed.step.reward == 0.0 && placed.step.continue_probability == 1.0,
           "空盤面への置き方は報酬0・継続1であること");
    expect(placed.next_state.rows[0] == 0b1111, "I は最下行の左4マスに落ちること");
    expect(empty.rows[0] == 0, "動力学は元の盤面を変えないこと");

    /* 最下行の右6マスと2行目を埋め、左4マスを I で埋めると1行消える（test_hard_drop_and_clear と同じ盤面） */
    TetrisState clear = make_initial_state(3, 0);
    clear.queue = {PieceKind::I};
    clear.rows[0] = 0b1111110000;
    clear.rows[1] = 0b1111110000;
    const auto cleared = simulator_dynamics(clear, Placement{0, 0});
    expect(cleared.step.reward == 1.0, "1行消えた手の報酬は消した行数の1であること");

    expect_throws_invalid([&] { simulator_dynamics(empty, Placement{0, 7}); }, "置けない列の手は拒否されること");

    TetrisState over = make_initial_state(3, 0);
    over.queue = {PieceKind::I};
    over.game_over = true;
    const auto absorbed = simulator_dynamics(over, Placement{0, 0});
    expect(absorbed.step.reward == 0.0 && absorbed.step.continue_probability == 0.0,
           "終局済みの盤面は報酬0・継続0であること");
    expect(absorbed.next_state.rows == over.rows && absorbed.next_state.game_over, "終局済みの盤面は変わらないこと");

    const auto policy = [](const TetrisState& state, std::size_t) {
        const auto placements = legal_placements(state);
        expect(!placements.empty(), "非終局の盤面には合法手があること");
        return placements.front();
    };
    const auto dynamics = [](const TetrisState& state, const Placement& placement) {
        return simulator_dynamics(state, placement);
    };
    const auto trajectory = imagine_rollout(make_initial_state(11, 6), 4, policy, dynamics);
    expect(trajectory.states.size() == 5 && trajectory.actions.size() == 4, "想像は4手分の状態列を返すこと");
    double reward_sum = 0.0;
    for (const double reward : trajectory.rewards)
        reward_sum += reward;
    expect(reward_sum == static_cast<double>(trajectory.states.back().lines_cleared),
           "報酬の合計は最終盤面の消去行数と一致すること");
}

} /* namespace */

int main() {
    struct Case {
        const char* name;
        void (*run)();
    };
    const std::vector<Case> cases = {
        {"piece_shapes", test_piece_shapes}, {"hard_drop_and_clear", test_hard_drop_and_clear},
        {"features", test_features},         {"seeded_bag", test_seeded_bag},
        {"game_over", test_game_over},       {"rejected_placement", test_rejected_placement},
        {"real_rollout", test_real_rollout}, {"simulator_dynamics", test_simulator_dynamics},
    };
    for (const Case& test : cases) {
        try {
            test.run();
        } catch (const std::exception& error) {
            std::cerr << test.name << " failed: " << error.what() << '\n';
            return 1;
        }
    }
    std::cout << "tetris_imagination tests passed\n";
    return 0;
}
