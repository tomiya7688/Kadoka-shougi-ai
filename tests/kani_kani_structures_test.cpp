#include "kadoka/kani_kani/specialist_structures.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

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
//   責務: [test_branch_priority: 分岐の優先度の和・範囲外の拒否・同点の順序・網羅率を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 5項の和を確かめる] [2: 範囲外と非有限を拒否する] [3: 同点は添字順にする] [4: 網羅率を確かめる],
//   副作用: [なし],
//   エラー: [検証の失敗は std::runtime_error]
// }
void test_branch_priority() {
    kk::BranchSignals all_half{0.5, 0.5, 0.5, 0.5, 0.5};
    expect(std::abs(kk::branch_priority(all_half) - 2.5) < 1e-9, "priority must be the sum of five signals");

    kk::BranchSignals zero{};
    expect(kk::branch_priority(zero) == 0.0, "all-zero signals must give zero priority");

    kk::BranchSignals over{0.0, 0.0, 0.0, 0.0, 1.5};
    expect_invalid([&over] { (void)kk::branch_priority(over); }, "out of range signal must be rejected");

    kk::BranchSignals nan_signal{std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0, 0.0, 0.0};
    expect_invalid([&nan_signal] { (void)kk::branch_priority(nan_signal); }, "NaN signal must be rejected");

    kk::BranchSignals inf_signal{0.0, 0.0, 0.0, std::numeric_limits<double>::infinity(), 0.0};
    expect_invalid([&inf_signal] { (void)kk::branch_priority(inf_signal); }, "infinite signal must be rejected");

    std::vector<kk::BranchSignals> branches{
        {0.1, 0.1, 0.1, 0.1, 0.1}, // 0: 優先度0.5
        {0.9, 0.9, 0.0, 0.0, 0.0}, // 1: 優先度1.8
        {0.9, 0.9, 0.0, 0.0, 0.0}, // 2: 優先度1.8（1と同点）
        {0.5, 0.0, 0.0, 0.0, 0.0}, // 3: 優先度0.5（0と同点）
    };
    const std::vector<std::size_t> order = kk::rank_branches(branches);
    expect(order.size() == 4, "rank must return one index per branch");
    expect((order == std::vector<std::size_t>{1, 2, 0, 3}), "rank must sort descending and break ties by index");
    expect(kk::rank_branches({}).empty(), "empty branches must give an empty order");

    std::vector<kk::BranchSignals> bad{{2.0, 0.0, 0.0, 0.0, 0.0}};
    expect_invalid([&bad] { (void)kk::rank_branches(bad); }, "rank must reject invalid branch");

    expect(std::abs(kk::branch_coverage(3, 4) - 0.75) < 1e-9, "coverage must be covered divided by total");
    expect(kk::branch_coverage(0, 5) == 0.0, "zero covered must give zero coverage");
    expect_invalid([] { (void)kk::branch_coverage(1, 0); }, "zero total must be rejected");
    expect_invalid([] { (void)kk::branch_coverage(5, 4); }, "covered above total must be rejected");
}

// {
//   責務: [make_test_graph: 二枚銀の協調攻撃の検証用グラフを作る],
//   引数: [なし],
//   戻り値: [頂点0・1が攻撃する銀、頂点2が飛、頂点3が相手の守備駒、辺は支え2本・突破依存1本],
//   処理: [1: 頂点を並べる] [2: 支え（2→0, 2→1）と突破依存（0→3）を並べる],
//   副作用: [なし],
//   エラー: [なし]
// }
kk::ClawGraph make_test_graph() {
    kk::ClawGraph graph;
    graph.nodes = {
        {kk::ClawNodeKind::AttackingSilver},
        {kk::ClawNodeKind::AttackingSilver},
        {kk::ClawNodeKind::Rook},
        {kk::ClawNodeKind::Defender},
    };
    graph.edges = {
        {2, 0, kk::ClawEdgeKind::Support},
        {2, 1, kk::ClawEdgeKind::Support},
        {0, 3, kk::ClawEdgeKind::BreakthroughDependency},
    };
    return graph;
}

// {
//   責務: [test_claw_graph: 協調攻撃グラフの端点検査・支えの数・種類別の辺数を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 正常なグラフを検査する] [2: 端点の範囲外と自己ループを拒否する] [3: 支えと辺の種類数を確かめる],
//   副作用: [なし],
//   エラー: [検証の失敗は std::runtime_error]
// }
void test_claw_graph() {
    const kk::ClawGraph graph = make_test_graph();
    kk::validate_claw_graph(graph);
    expect(kk::support_degree(graph, 0) == 1, "silver 0 must have one support");
    expect(kk::support_degree(graph, 1) == 1, "silver 1 must have one support");
    expect(kk::support_degree(graph, 3) == 0, "defender must have no support edge into it");
    expect(kk::count_edges(graph, kk::ClawEdgeKind::Support) == 2, "two support edges expected");
    expect(kk::count_edges(graph, kk::ClawEdgeKind::BreakthroughDependency) == 1, "one breakthrough edge expected");
    expect(kk::count_edges(graph, kk::ClawEdgeKind::ExchangeSequence) == 0, "no exchange edge expected");
    expect(kk::count_edges(kk::ClawGraph{}, kk::ClawEdgeKind::Support) == 0, "empty graph must have no edges");

    expect_invalid([&graph] { (void)kk::support_degree(graph, 4); }, "node index out of range must be rejected");

    kk::ClawGraph dangling = make_test_graph();
    dangling.edges.push_back({0, 9, kk::ClawEdgeKind::Support});
    expect_invalid([&dangling] { kk::validate_claw_graph(dangling); }, "edge endpoint out of range must be rejected");

    kk::ClawGraph loop = make_test_graph();
    loop.edges.push_back({1, 1, kk::ClawEdgeKind::DiscoveredLine});
    expect_invalid([&loop] { kk::validate_claw_graph(loop); }, "self loop must be rejected");
    expect_invalid([&loop] { (void)kk::count_edges(loop, kk::ClawEdgeKind::Support); },
                   "counting on an invalid graph must be rejected");
}

// {
//   責務: [test_leaderboard: 専門 leaderboard の順位（delta の降順・同点の添字順・空入力・不正入力の拒否）を検証する],
//   処理: [1: delta の異なる行と同点の行で順位を確かめる] [2: 空入力を確かめる] [3: 空 id・非有限のレーティングの拒否を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が失敗すれば std::runtime_error]
// }
void test_leaderboard() {
    const std::vector<kk::LeaderboardEntry> entries = {
        {"A", 1500.0, 1400.0}, // delta 100
        {"B", 1600.0, 1400.0}, // delta 200
        {"C", 1450.0, 1450.0}, // delta 0
        {"D", 1450.0, 1450.0}, // delta 0（C と同点）
        {"E", 1300.0, 1400.0}, // delta -100
    };
    const std::vector<std::size_t> order = kk::rank_specialist_leaderboard(entries);
    const std::vector<std::size_t> expected = {1, 0, 2, 3, 4};
    expect(order == expected, "leaderboard must sort by delta descending and keep index order on ties");
    expect(kk::rank_specialist_leaderboard({}).empty(), "empty leaderboard must give an empty order");

    expect_invalid([] { (void)kk::rank_specialist_leaderboard({{"", 1500.0, 1400.0}}); }, "empty id must be rejected");
    expect_invalid(
        [] { (void)kk::rank_specialist_leaderboard({{"X", std::numeric_limits<double>::quiet_NaN(), 1400.0}}); },
        "NaN rating must be rejected");
    expect_invalid(
        [] { (void)kk::rank_specialist_leaderboard({{"X", 1500.0, std::numeric_limits<double>::infinity()}}); },
        "infinite rating must be rejected");
}

} // namespace

// {
//   責務: [main: 分岐の優先度・協調攻撃グラフ・専門 leaderboard の検証を順に実行する],
//   引数: [なし],
//   戻り値: [0: 全て成功 / 1: いずれか失敗],
//   処理: [1: 各検証を実行する] [2: 失敗は理由を標準エラーへ出す],
//   副作用: [標準出力と標準エラーへ書く],
//   エラー: [検証の失敗は戻り値1]
// }
int main() {
    try {
        test_branch_priority();
        test_claw_graph();
        test_leaderboard();
    } catch (const std::exception& error) {
        std::cerr << "kani_kani_structures_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kani_kani_structures_test passed\n";
    return 0;
}
