#undef NDEBUG
#include "kadoka/tree/pure_tree.hpp"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace kadoka::shogi::tree;

namespace {

/*
{
  "責務": {
    "expect_invalid": "例外が送出されることを確認する。送出されなければ検査を失敗させる。"
  },
  "処理": [
    "例外が送出されることを確認する。送出されなければ検査を失敗させる。"
  ]
}
*/
template <typename Action> void expect_invalid(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{
  "責務": {
    "make_node": "識別子だけを設定した検査用ノードを作る。"
  },
  "処理": [
    "識別子だけを設定した検査用ノードを作る。"
  ]
}
*/
PureTreeNode make_node(std::string id, std::string position) {
    PureTreeNode node{};
    node.id = std::move(id);
    node.position_identity = std::move(position);
    node.path_identity = "path";
    return node;
}

/*
{
  "責務": {
    "make_edge": "検査用の辺を作る。統計の既定値は全出所で0とする。"
  },
  "処理": [
    "検査用の辺を作る。統計の既定値は全出所で0とする。"
  ]
}
*/
PureTreeEdge make_edge(std::string id, std::string parent, std::string child, std::string move) {
    PureTreeEdge edge{};
    edge.id = std::move(id);
    edge.parent_node_id = std::move(parent);
    edge.child_node_id = std::move(child);
    edge.move_usi = std::move(move);
    return edge;
}

/*
{
  "責務": {
    "source_names_round_trip": "出所名と列挙値が相互に変換でき、未知の名前を拒否することを確認する。"
  },
  "処理": [
    "出所名と列挙値が相互に変換でき、未知の名前を拒否することを確認する。"
  ]
}
*/
void source_names_round_trip() {
    for (std::size_t index = 0; index < kTreeSourceCount; ++index) {
        const auto source = static_cast<TreeSource>(index);
        assert(parse_tree_source(tree_source_name(source)) == source);
    }
    assert(tree_source_name(TreeSource::self) == "self");
    assert(tree_source_name(TreeSource::imported_model) == "imported_model");
    expect_invalid([] { return parse_tree_source("unknown"); });
    expect_invalid([] { return parse_tree_source(""); });
}

/*
{
  "責務": {
    "source_stats_are_kept_separate_and_aggregated": "出所別の統計が混ざらず、集計APIが全出所の合計を返すことを確認する。"
  },
  "処理": [
    "出所別の統計が混ざらず、集計APIが全出所の合計を返すことを確認する。"
  ]
}
*/
void source_stats_are_kept_separate_and_aggregated() {
    PureTree tree = PureTree::empty();
    PureTreeNode root = make_node("root", "pos-root");
    root.source_stats[static_cast<std::size_t>(TreeSource::self)] = SourceStats{3, 2, 1, 1.0};
    root.source_stats[static_cast<std::size_t>(TreeSource::league)] = SourceStats{2, 0, 2, -1.5};
    tree.add_node(root);
    tree.add_node(make_node("child", "pos-child"));
    tree.set_root("root");

    const PureTreeNode& stored = tree.nodes().front();
    const auto self = static_cast<std::size_t>(TreeSource::self);
    const auto league = static_cast<std::size_t>(TreeSource::league);
    assert(stored.source_stats[self].visits == 3);
    assert(stored.source_stats[self].wins == 2);
    assert(stored.source_stats[self].losses == 1);
    assert(stored.source_stats[self].value_sum == 1.0);
    assert(stored.source_stats[league].visits == 2);
    assert(stored.source_stats[league].losses == 2);
    assert(stored.source_stats[static_cast<std::size_t>(TreeSource::external)].visits == 0);

    const SourceStats total = aggregate_source_stats(stored.source_stats);
    assert(total.visits == 5);
    assert(total.wins == 2);
    assert(total.losses == 3);
    assert(total.value_sum == -0.5);

    const SourceStats empty_total = aggregate_source_stats(SourceStatsTable{});
    assert(empty_total.visits == 0 && empty_total.wins == 0 && empty_total.losses == 0);
    assert(empty_total.value_sum == 0.0);
}

/*
{
  "責務": {
    "invalid_source_stats_are_rejected": "出所別統計の整合性違反をノードと辺の両方で拒否することを確認する。"
  },
  "処理": [
    "出所別統計の整合性違反をノードと辺の両方で拒否することを確認する。"
  ]
}
*/
void invalid_source_stats_are_rejected() {
    PureTree tree = PureTree::empty();
    expect_invalid([&tree] {
        PureTreeNode node = make_node("bad-wins", "pos-bad-wins");
        node.source_stats[0] = SourceStats{1, 2, 0, 0.0};
        tree.add_node(node);
    });
    expect_invalid([&tree] {
        PureTreeNode node = make_node("bad-sum", "pos-bad-sum");
        node.source_stats[1] = SourceStats{1, 0, 0, 2.0};
        tree.add_node(node);
    });
    expect_invalid([&tree] {
        PureTreeNode node = make_node("bad-nan", "pos-bad-nan");
        node.source_stats[2] = SourceStats{1, 0, 0, std::numeric_limits<double>::quiet_NaN()};
        tree.add_node(node);
    });
    assert(tree.nodes().empty());

    tree.add_node(make_node("root", "pos-root"));
    tree.add_node(make_node("child", "pos-child"));
    tree.set_root("root");
    expect_invalid([&tree] {
        PureTreeEdge edge = make_edge("edge-bad", "root", "child", "7g7f");
        edge.source_stats[3] = SourceStats{0, 1, 0, 0.0};
        tree.add_edge(edge);
    });
    assert(tree.edges().empty());
}

/*
{
  "責務": {
    "source_stats_persist_and_reload": "出所別統計がテキストへ保存され、読み直しても値と出所が一致することを確認する。"
  },
  "処理": [
    "出所別統計がテキストへ保存され、読み直しても値と出所が一致することを確認する。"
  ]
}
*/
void source_stats_persist_and_reload() {
    PureTree tree = PureTree::empty();
    PureTreeNode root = make_node("root", "pos-root");
    root.visits = 4;
    root.wins = 2;
    root.losses = 1;
    root.draws = 1;
    root.mean_value = 0.25;
    root.source_stats[static_cast<std::size_t>(TreeSource::human)] = SourceStats{4, 2, 1, 0.3333333333333333};
    tree.add_node(root);
    tree.add_node(make_node("child", "pos-child"));
    tree.set_root("root");
    PureTreeEdge edge = make_edge("edge-1", "root", "child", "7g7f");
    edge.source_stats[static_cast<std::size_t>(TreeSource::imported_model)] = SourceStats{2, 1, 0, -0.75};
    tree.add_edge(edge);

    const std::string text = serialize_pure_tree(tree);
    assert(text.find("NODE_SOURCE\troot\thuman\t4\t2\t1\t") != std::string::npos);
    assert(text.find("EDGE_SOURCE\tedge-1\timported_model\t2\t1\t0\t") != std::string::npos);
    /* 訪問回数が0の出所は保存しない */
    assert(text.find("\tself\t") == std::string::npos);

    const PureTree loaded = deserialize_pure_tree(text);
    const PureTreeNode& node = loaded.nodes().front();
    const auto human = static_cast<std::size_t>(TreeSource::human);
    assert(node.source_stats[human].visits == 4);
    assert(node.source_stats[human].wins == 2);
    assert(node.source_stats[human].losses == 1);
    assert(node.source_stats[human].value_sum == 0.3333333333333333);
    assert(node.source_stats[static_cast<std::size_t>(TreeSource::self)].visits == 0);
    const PureTreeEdge& loaded_edge = loaded.edges().front();
    const auto imported = static_cast<std::size_t>(TreeSource::imported_model);
    assert(loaded_edge.source_stats[imported].visits == 2);
    assert(loaded_edge.source_stats[imported].value_sum == -0.75);
    assert(serialize_pure_tree(loaded) == text);
}

/*
{
  "責務": {
    "legacy_format_loads_with_empty_source_stats": "出所別統計を持たない従来形式は、そのまま読めて全出所が既定値になることを確認する。"
  },
  "処理": [
    "出所別統計を持たない従来形式は、そのまま読めて全出所が既定値になることを確認する。"
  ]
}
*/
void legacy_format_loads_with_empty_source_stats() {
    const std::string legacy = "KADOKA_PURE_TREE\t1\nROOT\troot\nNODE\troot\tpos-root\tpath\t0\t0\t0\t0\t0\n";
    const PureTree tree = deserialize_pure_tree(legacy);
    assert(tree.nodes().size() == 1);
    const SourceStats total = aggregate_source_stats(tree.nodes().front().source_stats);
    assert(total.visits == 0 && total.wins == 0 && total.losses == 0 && total.value_sum == 0.0);
    assert(serialize_pure_tree(tree).find("_SOURCE") == std::string::npos);
}

/*
{
  "責務": {
    "invalid_source_records_are_rejected": "出所別統計レコードの不正な入力を拒否することを確認する。"
  },
  "処理": [
    "出所別統計レコードの不正な入力を拒否することを確認する。"
  ]
}
*/
void invalid_source_records_are_rejected() {
    const std::string header = "KADOKA_PURE_TREE\t1\nROOT\troot\nNODE\troot\tpos-root\tpath\t0\t0\t0\t0\t0\n";
    expect_invalid([&header] { return deserialize_pure_tree(header + "NODE_SOURCE\tmissing\tself\t1\t1\t0\t1\n"); });
    expect_invalid([&header] { return deserialize_pure_tree(header + "NODE_SOURCE\troot\tunknown\t1\t1\t0\t1\n"); });
    expect_invalid([&header] { return deserialize_pure_tree(header + "NODE_SOURCE\troot\tself\t1\t1\t0\n"); });
    expect_invalid([&header] {
        return deserialize_pure_tree(header + "NODE_SOURCE\troot\tself\t1\t1\t0\t1\n"
                                              "NODE_SOURCE\troot\tself\t1\t1\t0\t1\n");
    });
    expect_invalid([&header] { return deserialize_pure_tree(header + "EDGE_SOURCE\tmissing\tself\t1\t1\t0\t1\n"); });
    expect_invalid([&header] { return deserialize_pure_tree(header + "NODE_SOURCE\troot\tself\t1\t2\t0\t1\n"); });
}

/*
{
  "責務": {
    "zero_visit_source_records_are_rejected": "訪問回数0の出所行を、ノードと辺の両方で読込時に拒否することを確認する。保存側は0の出所を省略する。"
  },
  "処理": [
    "訪問回数0の出所行を、ノードと辺の両方で読込時に拒否することを確認する。保存側は0の出所を省略する。"
  ]
}
*/
void zero_visit_source_records_are_rejected() {
    const std::string body = "KADOKA_PURE_TREE\t1\nROOT\troot\n"
                             "NODE\troot\tpos-root\tpath\t0\t0\t0\t0\t0\n"
                             "NODE\tchild\tpos-child\tpath\t0\t0\t0\t0\t0\n"
                             "EDGE\tedge-1\troot\tchild\t7g7f\t0\t0\t0\t0\t0\n";
    expect_invalid([&body] { return deserialize_pure_tree(body + "NODE_SOURCE\troot\tself\t0\t0\t0\t0\n"); });
    expect_invalid([&body] { return deserialize_pure_tree(body + "EDGE_SOURCE\tedge-1\tleague\t0\t0\t0\t0\n"); });
    /* 対照: 訪問回数が1以上の同じ構成は受理する */
    const PureTree accepted = deserialize_pure_tree(body + "EDGE_SOURCE\tedge-1\tleague\t1\t0\t0\t0.5\n");
    assert(accepted.edges().front().source_stats[static_cast<std::size_t>(TreeSource::league)].visits == 1);
}

/*
{
  "責務": {
    "aggregate_rejects_count_overflow": "出所別の件数合計が uint64 の上限を超える場合に std::overflow_error を送出し、上限ちょうどは受理することを確認する。"
  },
  "処理": [
    "出所別の件数合計が uint64 の上限を超える場合に std::overflow_error を送出し、上限ちょうどは受理することを確認する。"
  ]
}
*/
void aggregate_rejects_count_overflow() {
    constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();
    SourceStatsTable table{};
    table[static_cast<std::size_t>(TreeSource::self)] = SourceStats{kMax, 0, 0, 0.0};
    table[static_cast<std::size_t>(TreeSource::league)] = SourceStats{1, 0, 0, 0.0};
    bool overflowed = false;
    try {
        static_cast<void>(aggregate_source_stats(table));
    } catch (const std::overflow_error&) {
        overflowed = true;
    }
    assert(overflowed);
    /* 境界: 合計がちょうど上限の場合は溢れとみなさない */
    table[static_cast<std::size_t>(TreeSource::league)] = SourceStats{0, 0, 0, 0.0};
    assert(aggregate_source_stats(table).visits == kMax);
}

} /* namespace */

int main() {
    source_names_round_trip();
    source_stats_are_kept_separate_and_aggregated();
    invalid_source_stats_are_rejected();
    source_stats_persist_and_reload();
    legacy_format_loads_with_empty_source_stats();
    invalid_source_records_are_rejected();
    zero_visit_source_records_are_rejected();
    aggregate_rejects_count_overflow();
    return 0;
}
