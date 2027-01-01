#undef NDEBUG
#include "kadoka/json/json_document.hpp"
#include "kadoka/tree/pure_tree.hpp"
#include "kadoka/tuned_tree/teacher_export.hpp"

#include <cassert>
#include <cmath>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi::tree;
using kadoka::tuned_tree::export_teacher_jsonl;
using kadoka::tuned_tree::TeacherExportOptions;
using kadoka::tuned_tree::write_teacher_jsonl;
namespace json = kadoka::shogi::json;

namespace {

// 処理: 出力を捨てて export_teacher_jsonl を呼ぶ。例外の検査だけに使う。
void export_discarding(const PureTree& tree, const TeacherExportOptions& options) {
    static_cast<void>(export_teacher_jsonl(tree, options));
}

// 処理: 例外が送出されることを確認する。送出されなければ検査を失敗させる。
template <typename Action> void expect_invalid(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

// 処理: 識別子・局面・経路だけを設定したノードを作る。統計は全て0とする。
PureTreeNode make_node(std::string id, std::string position, std::string path) {
    PureTreeNode node{};
    node.id = std::move(id);
    node.position_identity = std::move(position);
    node.path_identity = std::move(path);
    return node;
}

// 処理: 統計を設定した辺を作る。平均評価値は与えた値とし、出所別統計は self に訪問を入れる。
PureTreeEdge make_edge(std::string id, std::string parent, std::string child, std::string move, std::uint64_t visits,
                       double mean_value) {
    PureTreeEdge edge{};
    edge.id = std::move(id);
    edge.parent_node_id = std::move(parent);
    edge.child_node_id = std::move(child);
    edge.move_usi = std::move(move);
    edge.visits = visits;
    edge.wins = visits / 2;
    edge.losses = visits - visits / 2;
    edge.mean_value = mean_value;
    edge.source_stats[static_cast<std::size_t>(TreeSource::self)].visits = visits;
    edge.source_stats[static_cast<std::size_t>(TreeSource::self)].value_sum = mean_value * static_cast<double>(visits);
    return edge;
}

// 処理: 既定の来歴を持つ出力オプションを作る。事前確率関数は空（不明）とする。
TeacherExportOptions default_options() {
    TeacherExportOptions options;
    options.algorithm = "uct";
    options.version = "1.0.0";
    options.prior_source = "none";
    return options;
}

// 処理: 根 r(P0) → a(P1)、r → b(P2 葉)、a → c(P3 葉) の木を作る。
// 候補の無い葉（b・c）は教師にならないため、出力は根 r と a の2局面になる。
PureTree make_sample_tree() {
    PureTree tree = PureTree::empty();
    tree.add_node(make_node("r", "P0", "p0"));
    tree.add_node(make_node("a", "P1", "p1"));
    tree.add_node(make_node("b", "P2", "p2"));
    tree.add_node(make_node("c", "P3", "p3"));
    tree.set_root("r");
    tree.add_edge(make_edge("e1", "r", "a", "7g7f", 6, 0.25));
    tree.add_edge(make_edge("e2", "r", "b", "2g2f", 4, -0.1));
    tree.add_edge(make_edge("e3", "a", "c", "3c3d", 3, 0.5));
    return tree;
}

// 処理: 行に分けた JSON を解析し、キーの集合が期待どおりかを確かめた上で値を返す。
json::Node parse_record(const std::string& line) {
    json::Node root = json::parse(line);
    assert(root.kind == json::Kind::Object);
    const std::vector<std::string> expected = {"format", "position",          "node_id",    "depth",
                                               "result", "post_search_value", "candidates", "provenance"};
    assert(root.keys.size() == expected.size());
    for (const auto& key : expected) {
        assert(root.find(key) != nullptr);
    }
    return root;
}

// 処理: 改行で区切った行の一覧を作る（末尾の改行で終わる前提）。
std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::string current;
    for (const char c : text) {
        if (c == '\n') {
            lines.push_back(current);
            current.clear();
        } else {
            current.push_back(c);
        }
    }
    assert(current.empty());
    return lines;
}

// 処理: 候補を含む局面だけが1行ずつ出力され、形式名・深さ・候補の統計・来歴が期待どおりであることを確認する。
void export_emits_one_record_per_position_with_candidates() {
    const PureTree tree = make_sample_tree();
    const std::string text = export_teacher_jsonl(tree, default_options());
    const auto lines = split_lines(text);
    assert(lines.size() == 2);

    // 根（深さ0）は候補が2本ある
    const json::Node root = parse_record(lines[0]);
    assert(root.find("format")->text == "kadoka.tuned_tree_teacher.v1");
    assert(root.find("position")->text == "P0");
    assert(root.find("node_id")->text == "r");
    assert(root.find("depth")->text == "0");
    assert(root.find("candidates")->values.size() == 2);
    const json::Node& first = root.find("candidates")->values[0];
    assert(first.find("move_usi")->text == "7g7f");
    assert(first.find("visits")->text == "6");
    assert(first.find("prior")->kind == json::Kind::Null);
    assert(first.find("source_stats")->keys.size() == kTreeSourceCount);

    // 局面 P1（深さ1）は候補が1本。P2 と P3 は葉なので出力されない
    const json::Node second = parse_record(lines[1]);
    assert(second.find("position")->text == "P1");
    assert(second.find("depth")->text == "1");
    assert(second.find("candidates")->values.size() == 1);

    const json::Node provenance = *root.find("provenance");
    assert(provenance.find("algorithm")->text == "uct");
    assert(provenance.find("version")->text == "1.0.0");
    assert(provenance.find("prior_source")->text == "none");
    assert(provenance.find("tree_schema_version")->text == "1");
    assert(provenance.find("tree_node_count")->text == "4");
    assert(provenance.find("tree_edge_count")->text == "3");
}

// 処理: 深さ2の局面（根→a→b→c のように2手目の子が候補を持つ）の depth が2になることを確認する。
void depth_counts_edges_from_root() {
    PureTree tree = PureTree::empty();
    tree.add_node(make_node("r", "P0", "p0"));
    tree.add_node(make_node("a", "P1", "p1"));
    tree.add_node(make_node("b", "P2", "p2"));
    tree.add_node(make_node("c", "P3", "p3"));
    tree.set_root("r");
    tree.add_edge(make_edge("e1", "r", "a", "7g7f", 1, 0.0));
    tree.add_edge(make_edge("e2", "a", "b", "3c3d", 1, 0.0));
    tree.add_edge(make_edge("e3", "b", "c", "2g2f", 1, 0.0));
    const auto lines = split_lines(export_teacher_jsonl(tree, default_options()));
    assert(lines.size() == 3);
    assert(parse_record(lines[2]).find("depth")->text == "2");
}

// 処理: 事前確率関数があるとき、各候補の prior に値が入り、供給元の名前が来歴に残ることを確認する。
void prior_function_fills_prior_and_records_source() {
    const PureTree tree = make_sample_tree();
    TeacherExportOptions options = default_options();
    options.prior_source = "policy_test";
    options.prior_of = [](const PureTreeEdge& edge) -> std::optional<double> {
        return edge.move_usi == "7g7f" ? std::optional<double>(0.75) : std::nullopt;
    };
    const auto lines = split_lines(export_teacher_jsonl(tree, options));
    const json::Node root = parse_record(lines[0]);
    const json::Node& first = root.find("candidates")->values[0];
    const json::Node& second = root.find("candidates")->values[1];
    assert(first.find("prior")->kind == json::Kind::Number);
    assert(std::stod(first.find("prior")->text) == 0.75);
    // 事前確率が不明の辺は 0 ではなく null になる
    assert(second.find("prior")->kind == json::Kind::Null);
    assert(root.find("provenance")->find("prior_source")->text == "policy_test");
}

// 処理: 来歴と事前確率の組み合わせが不整合、または値が不正なら拒否することを確認する。
void invalid_options_are_rejected() {
    const PureTree tree = make_sample_tree();

    TeacherExportOptions empty_algorithm = default_options();
    empty_algorithm.algorithm.clear();
    expect_invalid([&] { export_discarding(tree, empty_algorithm); });

    TeacherExportOptions empty_version = default_options();
    empty_version.version.clear();
    expect_invalid([&] { export_discarding(tree, empty_version); });

    // 事前確率関数が無いのに供給元の名前を書くのは矛盾
    TeacherExportOptions named_without_function = default_options();
    named_without_function.prior_source = "policy_test";
    expect_invalid([&] { export_discarding(tree, named_without_function); });

    // 事前確率関数があるのに供給元が none なのは矛盾
    TeacherExportOptions unnamed_with_function = default_options();
    unnamed_with_function.prior_of = [](const PureTreeEdge&) -> std::optional<double> { return 0.5; };
    expect_invalid([&] { export_discarding(tree, unnamed_with_function); });

    TeacherExportOptions negative_prior = default_options();
    negative_prior.prior_source = "policy_test";
    negative_prior.prior_of = [](const PureTreeEdge&) -> std::optional<double> { return -0.1; };
    expect_invalid([&] { export_discarding(tree, negative_prior); });

    TeacherExportOptions nan_prior = default_options();
    nan_prior.prior_source = "policy_test";
    nan_prior.prior_of = [](const PureTreeEdge&) -> std::optional<double> {
        return std::numeric_limits<double>::quiet_NaN();
    };
    expect_invalid([&] { export_discarding(tree, nan_prior); });
}

// 処理: 局面識別子に不正なUTF-8が含まれるなら拒否し、引用符・改行を含む文字列は解析で元に戻ることを確認する。
void strings_are_escaped_and_invalid_utf8_is_rejected() {
    PureTree tree = PureTree::empty();
    const std::string position = "P\"quote\\back\nline\tTab";
    tree.add_node(make_node("r", position, "p0"));
    tree.add_node(make_node("a", "P1", "p1"));
    tree.set_root("r");
    tree.add_edge(make_edge("e1", "r", "a", "7g7f", 1, 0.0));
    const auto lines = split_lines(export_teacher_jsonl(tree, default_options()));
    assert(parse_record(lines[0]).find("position")->text == position);

    // 不正なUTF-8の局面は、木へ入れる段階か出力の段階のどちらかで拒否されること
    expect_invalid([] {
        PureTree broken = PureTree::empty();
        broken.add_node(make_node("r", std::string("P\xFF", 2), "p0"));
        broken.add_node(make_node("a", "P1", "p1"));
        broken.set_root("r");
        broken.add_edge(make_edge("e1", "r", "a", "7g7f", 1, 0.0));
        export_discarding(broken, default_options());
    });
}

// 処理: 空木は空の出力になり、候補の無い木（根だけ）も空の出力になることを確認する。
void empty_and_leaf_only_trees_emit_nothing() {
    assert(export_teacher_jsonl(PureTree::empty(), default_options()).empty());

    PureTree single = PureTree::empty();
    single.add_node(make_node("r", "P0", "p0"));
    single.set_root("r");
    assert(export_teacher_jsonl(single, default_options()).empty());
}

// 処理: 候補の訪問・平均評価値・出所別統計が辺の値と一致し、出所の並びが固定であることを確認する。
void candidate_values_match_edges() {
    const PureTree tree = make_sample_tree();
    const auto lines = split_lines(export_teacher_jsonl(tree, default_options()));
    const json::Node root = parse_record(lines[0]);
    const json::Node& candidate = root.find("candidates")->values[1];
    assert(candidate.find("move_usi")->text == "2g2f");
    assert(candidate.find("visits")->text == "4");
    assert(std::stod(candidate.find("mean_value")->text) == -0.1);
    const json::Node* stats = candidate.find("source_stats");
    assert(stats != nullptr);
    assert(stats->keys[0] == "self");
    assert(stats->keys[4] == "imported_model");
    const json::Node* self = stats->find("self");
    assert(self != nullptr);
    assert(self->find("visits")->text == "4");
    assert(stats->find("league")->find("visits")->text == "0");
}

// 処理: write_teacher_jsonl が export_teacher_jsonl と同じ文字列を書き、書き込みに失敗したら例外を送出することを確認する。
void write_matches_export_and_reports_failure() {
    const PureTree tree = make_sample_tree();
    std::ostringstream out;
    write_teacher_jsonl(out, tree, default_options());
    assert(out.str() == export_teacher_jsonl(tree, default_options()));

    std::ostringstream failed;
    failed.setstate(std::ios::badbit);
    bool thrown = false;
    try {
        write_teacher_jsonl(failed, tree, default_options());
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    assert(thrown);
}

} // namespace

int main() {
    export_emits_one_record_per_position_with_candidates();
    depth_counts_edges_from_root();
    prior_function_fills_prior_and_records_source();
    invalid_options_are_rejected();
    strings_are_escaped_and_invalid_utf8_is_rejected();
    empty_and_leaf_only_trees_emit_nothing();
    candidate_values_match_edges();
    write_matches_export_and_reports_failure();
    return 0;
}
