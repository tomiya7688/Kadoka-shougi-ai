#include "kadoka/fate/fate_guide.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {

/*
{
  "責務": "expect: 失敗した契約検証を例外としてテスト失敗へ変換する",
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" },
  "戻り値": "なし",
  "処理": ["条件が偽なら std::runtime_error を送出する"]
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": "near: 2つの実数が許容誤差の範囲で一致するかを調べる",
  "引数": { "lhs": "一方の値", "rhs": "もう一方の値" },
  "戻り値": { "equal": "差が1e-6以下ならtrue" },
  "処理": ["差の絶対値を許容誤差と比べる"]
}
*/
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-6;
}

/*
{
  "責務": "make_prerequisite: 前提条件の節を作る",
  "引数": {
    "necessity": "必要度",
    "damage": "危険度",
    "confidence": "確からしさ",
    "destroy_cost": "壊す費用"
  },
  "戻り値": { "node": "前提条件の節" },
  "処理": ["役割を Prerequisite にして値を入れる"]
}
*/
kadoka::fate::FateNode make_prerequisite(double necessity, double damage, double confidence, double destroy_cost) {
    kadoka::fate::FateNode node;
    node.role = kadoka::fate::NodeRole::Prerequisite;
    node.necessity = necessity;
    node.damage = damage;
    node.confidence = confidence;
    node.destroy_cost = destroy_cost;
    return node;
}

/*
{
  "責務": "make_future: 相手の未来の目標の節を作る",
  "引数": { "damage": "未来が成立した時の危険さ" },
  "戻り値": { "node": "未来の目標の節" },
  "処理": ["役割を FutureEvent にして危険度を入れる"]
}
*/
kadoka::fate::FateNode make_future(double damage) {
    kadoka::fate::FateNode node;
    node.role = kadoka::fate::NodeRole::FutureEvent;
    node.necessity = 1.0;
    node.damage = damage;
    node.confidence = 1.0;
    node.destroy_cost = 0.0;
    return node;
}

/*
{
  "責務": "make_edge: 前提から結果への依存辺を作る",
  "引数": {
    "prerequisite": "前提の節番号",
    "consequence": "結果の節番号"
  },
  "戻り値": { "edge": "依存辺（依存の強さは1）" },
  "処理": ["依存の強さを1、証明済みを false にして辺を作る"]
}
*/
kadoka::fate::FateEdge make_edge(std::size_t prerequisite, std::size_t consequence) {
    kadoka::fate::FateEdge edge;
    edge.prerequisite = prerequisite;
    edge.consequence = consequence;
    edge.dependency_strength = 1.0;
    edge.proven = false;
    return edge;
}

/*
{
  "責務": "test_criticality: 危険度の式・0除算の回避・範囲外の拒否を検証する",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "必要度・危険度・共通依存・確からしさの積を壊す費用で割った値になるかを確かめる",
    "壊す費用が0でも有限の値になることを確かめる",
    "範囲外・NaN・負の値を std::invalid_argument で拒否することを確かめる"
  ]
}
*/
void test_criticality() {
    expect(near(kadoka::fate::criticality(0.5, 2.0, 3.0, 0.5, 1.0), 1.5), "危険度の式が一致しません");
    const double free_score = kadoka::fate::criticality(1.0, 1.0, 1.0, 1.0, 0.0);
    expect(std::isfinite(free_score) && free_score > 0.0, "壊す費用0で有限になりません");
    bool rejected = false;
    try {
        kadoka::fate::criticality(1.5, 1.0, 1.0, 1.0, 1.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "必要度の範囲外を拒否しません");
    rejected = false;
    try {
        kadoka::fate::criticality(0.5, std::nan(""), 1.0, 1.0, 1.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "NaN の危険度を拒否しません");
    rejected = false;
    try {
        kadoka::fate::criticality(0.5, 1.0, 1.0, 1.0, -1.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "負の壊す費用を拒否しません");
}

/*
{
  "責務": "test_shared_dependency: 共通依存の件数と推移（前提の前提）を検証する",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "2つの未来が同じ前提へ依存する時、その前提の件数が2になることを確かめる",
    "前提から別の前提を経て未来へ至る依存も数えることを確かめる",
    "未来の目標の件数は0になることを確かめる"
  ]
}
*/
void test_shared_dependency() {
    /* 節: 0=P0, 1=P1, 2=F0, 3=F1, 4=P2（P2 は P0 の前提） */
    kadoka::fate::FateGraph graph;
    graph.nodes = {make_prerequisite(1.0, 1.0, 1.0, 1.0), make_prerequisite(1.0, 1.0, 1.0, 1.0), make_future(3.0),
                   make_future(4.0), make_prerequisite(1.0, 1.0, 1.0, 1.0)};
    graph.edges = {make_edge(0, 2), make_edge(0, 3), make_edge(1, 2), make_edge(4, 0)};
    const std::vector<std::size_t> counts = kadoka::fate::shared_dependency_counts(graph);
    expect(counts.size() == 5, "件数の数が節数と一致しません");
    expect(counts[0] == 2, "共通の前提の件数が2になりません");
    expect(counts[1] == 1, "単独の前提の件数が1になりません");
    expect(counts[2] == 0 && counts[3] == 0, "未来の目標の件数が0になりません");
    expect(counts[4] == 2, "前提の前提が未来へ至る件数を数えません");
}

/*
{
  "責務": "test_graph_validation: 循環・添字・役割・値の範囲・探索量の上限の拒否を検証する",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "循環と自己参照を拒否することを確かめる",
    "範囲外の添字と、前提でない節を前提とする辺を拒否することを確かめる",
    "依存の強さが範囲外の辺を拒否することを確かめる",
    "節数・未来の目標数が上限を超える時に拒否することを確かめる"
  ]
}
*/
void test_graph_validation() {
    bool rejected = false;
    kadoka::fate::FateGraph cycle;
    cycle.nodes = {make_prerequisite(1.0, 1.0, 1.0, 1.0), make_prerequisite(1.0, 1.0, 1.0, 1.0)};
    cycle.edges = {make_edge(0, 1), make_edge(1, 0)};
    try {
        kadoka::fate::validate_graph(cycle);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "循環を拒否しません");

    rejected = false;
    kadoka::fate::FateGraph self_loop;
    self_loop.nodes = {make_prerequisite(1.0, 1.0, 1.0, 1.0)};
    self_loop.edges = {make_edge(0, 0)};
    try {
        kadoka::fate::validate_graph(self_loop);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "自己参照を拒否しません");

    rejected = false;
    kadoka::fate::FateGraph bad_index;
    bad_index.nodes = {make_prerequisite(1.0, 1.0, 1.0, 1.0), make_future(1.0)};
    bad_index.edges = {make_edge(0, 5)};
    try {
        kadoka::fate::validate_graph(bad_index);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "範囲外の添字を拒否しません");

    rejected = false;
    kadoka::fate::FateGraph future_as_prerequisite;
    future_as_prerequisite.nodes = {make_future(1.0), make_future(1.0)};
    future_as_prerequisite.edges = {make_edge(0, 1)};
    try {
        kadoka::fate::validate_graph(future_as_prerequisite);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "未来の目標を前提とする辺を拒否しません");

    rejected = false;
    kadoka::fate::FateGraph strength;
    strength.nodes = {make_prerequisite(1.0, 1.0, 1.0, 1.0), make_future(1.0)};
    strength.edges = {make_edge(0, 1)};
    strength.edges[0].dependency_strength = 2.0;
    try {
        kadoka::fate::validate_graph(strength);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "依存の強さの範囲外を拒否しません");

    kadoka::fate::FateGraph small;
    small.nodes = {make_prerequisite(1.0, 1.0, 1.0, 1.0), make_future(1.0), make_future(1.0)};
    kadoka::fate::FateBudget budget;
    budget.max_fate_nodes = 2;
    rejected = false;
    try {
        kadoka::fate::check_budget(small, budget);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "節数の上限を超えても拒否しません");

    budget.max_fate_nodes = 3;
    budget.max_future_lines = 1;
    rejected = false;
    try {
        kadoka::fate::check_budget(small, budget);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "未来の目標数の上限を超えても拒否しません");

    budget.max_future_lines = 2;
    kadoka::fate::check_budget(small, budget);
}

/*
{
  "責務": "test_fate_break: 前提破壊の得点の符号と、変化が無い時の0を検証する",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "共通の前提を壊すと得点が正になることを確かめる",
    "変化が無ければ得点が0になることを確かめる",
    "危険が増える変化では得点が負になることを確かめる",
    "節数や役割が違う2つのグラフを拒否することを確かめる"
  ]
}
*/
void test_fate_break() {
    kadoka::fate::FateGraph before;
    before.nodes = {make_prerequisite(1.0, 2.0, 1.0, 1.0), make_future(3.0), make_future(4.0)};
    before.edges = {make_edge(0, 1), make_edge(0, 2)};

    kadoka::fate::FateGraph destroyed = before;
    destroyed.nodes[0].necessity = 0.0;
    const double gain = kadoka::fate::fate_break_score(before, destroyed);
    expect(gain > 0.0, "共通の前提を壊しても得点が正になりません");
    expect(near(kadoka::fate::fate_break_score(before, before), 0.0), "変化が無いのに得点が0になりません");

    kadoka::fate::FateGraph worse = before;
    worse.nodes[0].necessity = 1.0;
    worse.nodes[0].damage = 5.0;
    expect(kadoka::fate::fate_break_score(before, worse) < 0.0, "危険が増えた時に得点が負になりません");

    bool rejected = false;
    kadoka::fate::FateGraph shorter;
    shorter.nodes = {make_prerequisite(1.0, 1.0, 1.0, 1.0)};
    try {
        kadoka::fate::fate_break_score(before, shorter);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "節数が違うグラフを拒否しません");
}

/*
{
  "責務": "test_selection: 強さの床・床の無効化・同点・空候補・不正な床を検証する",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "床が広い時は前提破壊が大きい候補を選ぶことを確かめる",
    "床が狭い時は基本評価が低い候補を除くことを確かめる",
    "床を外すと基本評価が低くても前提破壊が最大の候補を選ぶことを確かめる",
    "同点は添字の小さい候補を選ぶことを確かめる",
    "空候補と負の床の扱いを確かめる"
  ]
}
*/
void test_selection() {
    const std::vector<kadoka::fate::CandidateFate> candidates = {
        {100, 0.1},
        {60, 0.9},
        {100, 0.5},
    };

    const kadoka::fate::FateSelection wide = kadoka::fate::select_fate_break(candidates, 50);
    expect(wide.eligible_count == 3 && wide.position && *wide.position == 1, "床50で添字1が選ばれません");

    const kadoka::fate::FateSelection narrow = kadoka::fate::select_fate_break(candidates, 30);
    expect(narrow.eligible_count == 2 && narrow.position && *narrow.position == 2, "床30の除外が正しくありません");

    const kadoka::fate::FateSelection pure = kadoka::fate::select_fate_break(candidates, std::nullopt);
    expect(pure.eligible_count == 3 && pure.position && *pure.position == 1, "床を外した時に最大の得点を選びません");

    const std::vector<kadoka::fate::CandidateFate> tied = {{100, 0.5}, {100, 0.5}};
    const kadoka::fate::FateSelection tie = kadoka::fate::select_fate_break(tied, std::nullopt);
    expect(tie.position && *tie.position == 0, "同点で添字の小さい候補を選びません");

    const kadoka::fate::FateSelection empty = kadoka::fate::select_fate_break({}, 50);
    expect(!empty.position && empty.eligible_count == 0, "空の候補で結果が空になりません");

    bool rejected = false;
    try {
        kadoka::fate::select_fate_break(candidates, -1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "負の床を拒否しません");
}

} // namespace

int main() {
    try {
        test_criticality();
        test_shared_dependency();
        test_graph_validation();
        test_fate_break();
        test_selection();
    } catch (const std::exception& error) {
        std::cerr << "fate_guide_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "fate_guide_test passed\n";
    return 0;
}
