#include "kadoka/kani_kani/claw_evaluation.hpp"
#include "kadoka/kani_kani/stall_forecast.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

namespace kk = kadoka::kanikani;

// {
//   責務: [expect: 失敗した契約検証を理由と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら std::runtime_error]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [expect_invalid: 関数が invalid_argument を送出することを確かめる],
//   引数: [action: 呼び出す処理] [message: 失敗理由],
//   処理: [1: 処理を実行する] [2: invalid_argument が出なければ失敗とする],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [送出されなければ std::runtime_error]
// }
template <typename Action> void expect_invalid(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [make_node: 頂点の種類から頂点を作る],
//   引数: [kind: 頂点の種類],
//   処理: [1: kind を持つ頂点を返す],
//   戻り値: [頂点],
//   副作用: [なし],
//   エラー: [なし]
// }
kk::ClawNode make_node(kk::ClawNodeKind kind) {
    kk::ClawNode node;
    node.kind = kind;
    return node;
}

// {
//   責務: [make_edge: 辺を作る],
//   引数: [from: 始点] [to: 終点] [kind: 辺の種類],
//   処理: [1: 値を詰めた辺を返す],
//   戻り値: [辺],
//   副作用: [なし],
//   エラー: [なし]
// }
kk::ClawEdge make_edge(std::size_t from, std::size_t to, kk::ClawEdgeKind kind) {
    kk::ClawEdge edge;
    edge.from = from;
    edge.to = to;
    edge.kind = kind;
    return edge;
}

// {
//   責務: [test_claw_evaluation: 協調攻撃グラフの各項・既定の合計・捨て駒の減点・不正入力の拒否を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 空のグラフは0] [2: 相互の支えは1] [3: 全項が飽和すると合計は1] [4: 捨て駒依存は減点] [5: 不正な入力を拒否する],
//   副作用: [なし],
//   エラー: [検証の失敗は std::runtime_error]
// }
void test_claw_evaluation() {
    const kk::ClawScore empty = kk::evaluate_claw_graph(kk::ClawGraph{});
    expect(empty.total == 0.0 && empty.two_claw_coordination == 0.0, "empty graph must score zero");

    using K = kk::ClawNodeKind;
    using E = kk::ClawEdgeKind;
    kk::ClawGraph mutual;
    mutual.nodes = {make_node(K::AttackingSilver), make_node(K::AttackingSilver)};
    mutual.edges = {make_edge(0, 1, E::Support), make_edge(1, 0, E::Support)};
    expect(kk::evaluate_claw_graph(mutual).two_claw_coordination == 1.0, "mutual silver support must saturate");

    kk::ClawGraph one_way = mutual;
    one_way.edges = {make_edge(0, 1, E::Support)};
    expect(std::abs(kk::evaluate_claw_graph(one_way).two_claw_coordination - 0.5) < 1e-9,
           "one-way silver support must give half");

    // 0,1: 銀 / 2: 飛 / 3,4: 守備駒 / 5: 角 / 6: 桂
    kk::ClawGraph full;
    full.nodes = {make_node(K::AttackingSilver), make_node(K::AttackingSilver), make_node(K::Rook),
                  make_node(K::Defender),        make_node(K::Defender),        make_node(K::Bishop),
                  make_node(K::Knight)};
    full.edges = {make_edge(0, 1, E::Support),
                  make_edge(1, 0, E::Support),
                  make_edge(2, 3, E::ExchangeSequence),
                  make_edge(5, 4, E::ExchangeSequence),
                  make_edge(0, 3, E::BreakthroughDependency),
                  make_edge(1, 3, E::BreakthroughDependency),
                  make_edge(2, 4, E::BreakthroughDependency),
                  make_edge(6, 3, E::DiscoveredLine)};
    const kk::ClawScore saturated = kk::evaluate_claw_graph(full);
    expect(std::abs(saturated.total - 1.0) < 1e-9, "all positive items saturated must give total 1.0");

    kk::ClawGraph sacrifice = full;
    sacrifice.edges.push_back(make_edge(0, 4, E::SacrificeDependency));
    const kk::ClawScore sacrificed = kk::evaluate_claw_graph(sacrifice);
    expect(std::abs(sacrificed.sacrifice_dependency - 0.5) < 1e-9, "one sacrifice edge must give 0.5");
    expect(std::abs(sacrificed.total - 0.95) < 1e-9, "sacrifice must subtract its penalty");

    kk::ClawGraph self_loop = mutual;
    self_loop.edges = {make_edge(0, 0, E::Support)};
    expect_invalid([&] { (void)kk::evaluate_claw_graph(self_loop); }, "self loop must be rejected");

    kk::ClawGraph out_of_range = mutual;
    out_of_range.edges = {make_edge(0, 2, E::Support)};
    expect_invalid([&] { (void)kk::evaluate_claw_graph(out_of_range); }, "out of range edge must be rejected");

    kk::ClawWeights bad_weight;
    bad_weight.two_claw = -0.1;
    expect_invalid([&] { (void)kk::evaluate_claw_graph(full, bad_weight); }, "negative weight must be rejected");
    bad_weight.two_claw = std::numeric_limits<double>::quiet_NaN();
    expect_invalid([&] { (void)kk::evaluate_claw_graph(full, bad_weight); }, "NaN weight must be rejected");
}

// {
//   責務: [test_stall_forecast: 停滞の予測手数とリスク・対応の選択・不正入力の拒否を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 予測手数とリスクを確かめる] [2: 閾値未満は Continue] [3: 対応の優先順を確かめる] [4: 不正な入力を拒否する],
//   副作用: [なし],
//   エラー: [検証の失敗は std::runtime_error]
// }
void test_stall_forecast() {
    kk::StallInputs inputs;
    inputs.remaining_attack_resources = 4;
    inputs.opponent_consolidation_moves = 20;
    inputs.counterattack_arrival_moves = 5;
    inputs.attack_fronts_left = 2;
    const kk::StallForecast forecast = kk::forecast_stall(inputs);
    expect(std::abs(forecast.moves_until_stall - 8.0) < 1e-9, "moves must be resources times moves per resource");
    expect(std::abs(forecast.stall_risk - 0.2) < 1e-9, "risk must be 1 - moves / horizon");
    expect(kk::select_stall_response(inputs, forecast) == kk::StallResponse::Continue,
           "low risk must continue the attack");

    kk::StallInputs starved = inputs;
    starved.remaining_attack_resources = 0;
    const kk::StallForecast starved_forecast = kk::forecast_stall(starved);
    expect(starved_forecast.moves_until_stall == 0.0 && starved_forecast.stall_risk == 1.0,
           "no resources must give stall risk 1");

    kk::StallInputs slow_opponent = inputs;
    slow_opponent.opponent_consolidation_moves = 3;
    expect(std::abs(kk::forecast_stall(slow_opponent).moves_until_stall - 3.0) < 1e-9,
           "moves must be the smaller of resources and consolidation");

    kk::StallInputs urgent = starved;
    urgent.counterattack_arrival_moves = 1;
    expect(kk::select_stall_response(urgent, starved_forecast) == kk::StallResponse::EmergencyKingSafety,
           "near counterattack must prefer king safety");

    kk::StallInputs fronts = starved;
    fronts.counterattack_arrival_moves = 5;
    expect(kk::select_stall_response(fronts, starved_forecast) == kk::StallResponse::ChangeAttackFront,
           "stall with two fronts must change the attack front");

    kk::StallInputs one_front = fronts;
    one_front.attack_fronts_left = 1;
    one_front.remaining_attack_resources = 1;
    const kk::StallForecast one_front_forecast = kk::forecast_stall(one_front);
    expect(kk::select_stall_response(one_front, one_front_forecast) == kk::StallResponse::StructureConversion,
           "stall with one front and resources must convert the structure");

    one_front.remaining_attack_resources = 0;
    const kk::StallForecast no_resource_forecast = kk::forecast_stall(one_front);
    expect(kk::select_stall_response(one_front, no_resource_forecast) == kk::StallResponse::Simplification,
           "stall without resources must simplify");

    expect_invalid([&] { (void)kk::select_stall_response(inputs, forecast, 1.5); },
                   "threshold above 1 must be rejected");
    expect_invalid([&] { (void)kk::select_stall_response(inputs, forecast, std::numeric_limits<double>::quiet_NaN()); },
                   "NaN threshold must be rejected");

    kk::StallInputs zero_consolidation = inputs;
    zero_consolidation.opponent_consolidation_moves = 0;
    expect_invalid([&] { (void)kk::forecast_stall(zero_consolidation); }, "zero consolidation must be rejected");

    kk::StallInputs too_many_fronts = inputs;
    too_many_fronts.attack_fronts_left = kk::kMaxAttackFronts + 1;
    expect_invalid([&] { (void)kk::forecast_stall(too_many_fronts); }, "too many fronts must be rejected");
}

} // namespace

// {
//   責務: [main: 協調攻撃グラフの評価と攻撃の停滞の予測を順に検証する],
//   引数: [なし],
//   戻り値: [0: 全て成功 / 1: いずれか失敗],
//   処理: [1: 各検証を実行する] [2: 失敗は理由を標準エラーへ出す],
//   副作用: [標準出力と標準エラーへ書く],
//   エラー: [検証の失敗は戻り値1]
// }
int main() {
    try {
        test_claw_evaluation();
        test_stall_forecast();
    } catch (const std::exception& error) {
        std::cerr << "kani_kani_forecast_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kani_kani_forecast_test passed\n";
    return 0;
}
