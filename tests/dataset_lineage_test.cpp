#include "kadoka/dataset/dataset_lineage.hpp"
#include "kadoka/dataset/dataset_transformer.hpp"

#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::dataset::ancestors_of;
using kadoka::dataset::check_source_quota;
using kadoka::dataset::DatasetRole;
using kadoka::dataset::find_leak_findings;
using kadoka::dataset::is_valid_registry_id;
using kadoka::dataset::LeakFinding;
using kadoka::dataset::LineageNode;
using kadoka::dataset::resolve_generations;
using kadoka::dataset::validate_lineage_nodes;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [expect_throw: 不正入力が例外で拒否されることを確かめる],
//   処理: [1: 関数を実行する] [2: std::invalid_argument が出なければ失敗にする],
//   引数: [message: 失敗理由] [action: 実行する処理],
//   戻り値: [],
//   エラー: [例外が出なければruntime_error]
// }
template <typename Action> void expect_throw(const std::string& message, Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [make_node: テスト用のDatasetノードを作る],
//   処理: [1: 内容IDを内容の種になる文字列から作る] [2: 指定の値を入れる],
//   引数: [id: dataset_id] [parents: 親] [role: 用途] [seed: 内容の種] [games: 対局ID] [series: 系列ID] [records: 件数] [source: 生成元],
//   戻り値: [node: 作ったノード],
//   副作用: [なし]
// }
LineageNode make_node(const std::string& id, std::vector<std::string> parents, DatasetRole role,
                      const std::string& seed, std::vector<std::string> games, std::vector<std::string> series,
                      std::uint64_t records, const std::string& source = "self_play") {
    LineageNode node;
    node.dataset_id = id;
    node.parent_ids = std::move(parents);
    node.role = role;
    node.source_type = source;
    node.content_id = "sha256:" + kadoka::dataset::sha256_hex(seed);
    node.record_count = records;
    node.game_ids = std::move(games);
    node.series_ids = std::move(series);
    return node;
}

// {
//   責務: [test_identifier_rules: 安定IDの形式を既存のRegistryと同じ規則で判定する],
//   処理: [1: 正しい形式を受理する] [2: 大文字・空白・予約名・長すぎる値を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_identifier_rules() {
    require(is_valid_registry_id("train_2026-a"), "正しいIDを拒否しました");
    require(!is_valid_registry_id("Train"), "大文字のIDを受理しました");
    require(!is_valid_registry_id("a b"), "空白のIDを受理しました");
    require(!is_valid_registry_id("con"), "予約名を受理しました");
    require(!is_valid_registry_id("com3"), "予約名 com3 を受理しました");
    require(!is_valid_registry_id(std::string(129, 'a')), "129文字のIDを受理しました");
}

// {
//   責務: [test_validation_rejects_bad_graphs: 重複・欠落・自己参照・循環を拒否する],
//   処理: [1: 正しいDAGを受理する] [2: 各不正を例外にする],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_validation_rejects_bad_graphs() {
    const auto root = make_node("root", {}, DatasetRole::training, "root", {"g1"}, {}, 10);
    const auto child = make_node("child", {"root"}, DatasetRole::training, "child", {"g2"}, {}, 5);
    const std::vector<LineageNode> valid{root, child};
    validate_lineage_nodes(valid);

    expect_throw("重複IDを拒否していません", [&] {
        const std::vector<LineageNode> nodes{root, root};
        validate_lineage_nodes(nodes);
    });
    expect_throw("欠落した親を拒否していません", [&] {
        const auto orphan = make_node("orphan", {"missing"}, DatasetRole::training, "orphan", {}, {}, 1);
        const std::vector<LineageNode> nodes{orphan};
        validate_lineage_nodes(nodes);
    });
    expect_throw("自己参照を拒否していません", [&] {
        const auto self = make_node("self", {"self"}, DatasetRole::training, "self", {}, {}, 1);
        const std::vector<LineageNode> nodes{self};
        validate_lineage_nodes(nodes);
    });
    expect_throw("同じ親の重複を拒否していません", [&] {
        const auto twice = make_node("twice", {"root", "root"}, DatasetRole::training, "twice", {}, {}, 1);
        const std::vector<LineageNode> nodes{root, twice};
        validate_lineage_nodes(nodes);
    });
    expect_throw("循環を拒否していません", [&] {
        auto a = make_node("a", {"b"}, DatasetRole::training, "a", {}, {}, 1);
        auto b = make_node("b", {"a"}, DatasetRole::training, "b", {}, {}, 1);
        const std::vector<LineageNode> nodes{a, b};
        validate_lineage_nodes(nodes);
    });
    expect_throw("不正な内容IDを拒否していません", [&] {
        auto bad = root;
        bad.content_id = "sha256:ABC";
        const std::vector<LineageNode> nodes{bad};
        validate_lineage_nodes(nodes);
    });
}

// {
//   責務: [test_multi_parent_generations: 複数親の世代を親の最大値+1で求める],
//   処理: [1: 根は0になる] [2: 2親を持つノードは親の最大値+1になる] [3: 全祖先を重複なしに列挙する],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_multi_parent_generations() {
    const auto a = make_node("a", {}, DatasetRole::training, "a", {}, {}, 1);
    const auto b = make_node("b", {}, DatasetRole::training, "b", {}, {}, 1);
    const auto c = make_node("c", {"a"}, DatasetRole::training, "c", {}, {}, 1);
    const auto d = make_node("d", {"c", "b"}, DatasetRole::training, "d", {}, {}, 1);
    const auto e = make_node("e", {"a", "b"}, DatasetRole::training, "e", {}, {}, 1);
    const std::vector<LineageNode> nodes{a, b, c, d, e};
    const auto generations = resolve_generations(nodes);
    require(generations.at("a") == 0 && generations.at("b") == 0, "根の世代が0になりません");
    require(generations.at("c") == 1 && generations.at("e") == 1, "1親の世代が親+1になりません");
    require(generations.at("d") == 2, "複数親の世代が最大親+1になりません");

    const auto ancestors = ancestors_of(nodes, "d");
    const std::vector<std::string> expected{"a", "b", "c"};
    require(ancestors == expected, "祖先の列挙が一致しません");
}

// {
//   責務: [test_clean_set_has_no_leak: 重複も派生もない集合では漏洩を報告しない],
//   処理: [1: 用途の異なる独立した2Datasetを検査する] [2: 漏洩がないことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_clean_set_has_no_leak() {
    const auto train = make_node("train", {}, DatasetRole::training, "t", {"g1"}, {"s1"}, 10);
    const auto bench = make_node("bench", {}, DatasetRole::benchmark, "b", {"g2"}, {"s2"}, 10);
    const std::vector<LineageNode> nodes{train, bench};
    require(find_leak_findings(nodes).empty(), "独立した集合で漏洩を報告しました");
}

// {
//   責務: [test_game_series_and_content_overlap: 対局・系列・内容の重複を用途の異なる組で検出する],
//   処理: [1: 対局IDの重複を検出する] [2: 系列IDの重複を検出する] [3: 別IDの同一内容を検出する] [4: 同じ用途どうしは報告しない],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_game_series_and_content_overlap() {
    const auto train = make_node("train", {}, DatasetRole::training, "same", {"g1", "g2"}, {"s1"}, 10);
    const auto bench = make_node("bench", {}, DatasetRole::benchmark, "same", {"g2"}, {"s1"}, 10);
    const auto other = make_node("other", {}, DatasetRole::validation, "x", {"g2"}, {}, 1);
    const std::vector<LineageNode> nodes{train, bench, other};
    const auto findings = find_leak_findings(nodes);

    int game_hits = 0;
    int series_hits = 0;
    int content_hits = 0;
    for (const auto& finding : findings) {
        if (finding.kind == "game_overlap") {
            ++game_hits;
        } else if (finding.kind == "series_overlap") {
            ++series_hits;
        } else if (finding.kind == "content_duplicate") {
            ++content_hits;
        }
    }
    // g2 は train と bench、train と other、bench と other の3組で重なる（用途が違う組）。
    require(game_hits == 3, "対局IDの重複が3組で検出されません");
    require(series_hits == 1, "系列IDの重複が検出されません");
    require(content_hits == 1, "同一内容の別IDが検出されません");
    // 同じ用途どうしは、対局ID・系列ID・内容が重なっていても漏洩として報告しない。
    // 2件とも benchmark で、対局ID g2 と系列 s1 を共有し、内容IDも同一にする。
    const auto second_bench = make_node("bench2", {}, DatasetRole::benchmark, "same", {"g2"}, {"s1"}, 1);
    const std::vector<LineageNode> same_role{bench, second_bench};
    require(find_leak_findings(same_role).empty(), "同じ用途どうしの重複を漏洩として報告しました");
}

// {
//   責務: [test_derived_leak_through_chain: 評価データから多段の派生で学習に混ざる経路を検出する],
//   処理: [1: 評価Datasetを親に持つ中間Datasetを作る] [2: 中間を親に持つ学習Datasetを作る] [3: 対局が重ならなくても経路で検出されることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_derived_leak_through_chain() {
    const auto bench = make_node("bench", {}, DatasetRole::benchmark, "b", {"g-bench"}, {}, 10);
    const auto middle = make_node("middle", {"bench"}, DatasetRole::validation, "m", {"g-mid"}, {}, 5, "derived");
    const auto train = make_node("train", {"middle"}, DatasetRole::training, "t", {"g-train"}, {}, 7, "derived");
    const std::vector<LineageNode> nodes{bench, middle, train};
    const auto findings = find_leak_findings(nodes);

    bool found_path = false;
    for (const auto& finding : findings) {
        if (finding.kind == "lineage_path" && finding.detail == "train>bench") {
            found_path = true;
        }
    }
    require(found_path, "評価データから学習への派生経路を検出できません");
    // 中間の validation は benchmark と学習の両方に対して漏洩の組になる。
    require(findings.size() >= 2, "派生経路の検出件数が不足しています");
}

// {
//   責務: [test_source_quota: source別の件数上限を超えた種類だけを報告する],
//   処理: [1: 同じ種類の件数を合計する] [2: 上限を超えた種類を報告する] [3: 合計0の種類は超過にしない],
//   引数: [],
//   戻り値: [],
//   副作用: [失敗時は例外を送出する]
// }
void test_source_quota() {
    const auto a = make_node("a", {}, DatasetRole::training, "a", {}, {}, 3);
    const auto b = make_node("b", {}, DatasetRole::training, "b", {}, {}, 4);
    const std::vector<LineageNode> nodes{a, b};
    const std::map<std::string, std::uint64_t> limits{{"self_play", 5}, {"imported", 100}};
    const auto violations = check_source_quota(nodes, limits);
    require(violations.size() == 1, "上限超過の件数が一致しません");
    require(violations[0].source_type == "self_play" && violations[0].actual == 7 && violations[0].limit == 5,
            "上限超過の内容が一致しません");
}

} // namespace

int main() {
    try {
        test_identifier_rules();
        test_validation_rejects_bad_graphs();
        test_multi_parent_generations();
        test_clean_set_has_no_leak();
        test_game_series_and_content_overlap();
        test_derived_leak_through_chain();
        test_source_quota();
    } catch (const std::exception& error) {
        std::cerr << "dataset_lineage_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "dataset_lineage_test passed\n";
    return 0;
}
