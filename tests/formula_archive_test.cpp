#include "kadoka/formula_search/formula_archive.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::formula_search::ArchiveEntry;
using kadoka::formula_search::FeatureVector;
using kadoka::formula_search::FormulaArchive;
using kadoka::formula_search::FormulaSpec;
using kadoka::formula_search::generate_random_formula;
using kadoka::formula_search::kMaxDepth;
using kadoka::formula_search::kMaxNodes;
using kadoka::formula_search::Node;
using kadoka::formula_search::Op;

/* {
  "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "期待条件が偽のとき"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"depth_of": "部分木の深さ（根を1とする）を返す"},
  "処理": ["子の最大の深さに1を加える"],
  "引数": {"node": "部分木の根"},
  "戻り値": {"depth": "深さ"},
  "副作用": {},
  "エラー": {}
} */
std::size_t depth_of(const Node& node) {
    std::size_t deepest = 0;
    for (const auto& child : node.children)
        deepest = std::max(deepest, depth_of(child));
    return deepest + 1;
}

/* {
  "責務": {"test_generator_bounds": "生成した式がノード数・深さの上限を守り、検証を通ることを確かめる"},
  "処理": [
    "種と最大深さを変えて多数の式を作る",
    "ノード数・深さが上限以内かを検査する",
    "有効な特徴量で評価しても例外が出ないことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "上限を超えた式があった時"}
} */
void test_generator_bounds() {
    const std::vector<std::size_t> depths{1, 2, 3, 5, kMaxDepth, kMaxDepth + 4};
    FeatureVector features;
    features.q = 0.25;
    features.p = 0.5;
    features.n_parent = 10.0;
    features.n_child = 3.0;
    for (const auto max_depth : depths) {
        const std::size_t limit = std::min(max_depth, kMaxDepth);
        for (std::uint64_t seed = 0; seed < 400; ++seed) {
            const FormulaSpec spec = generate_random_formula(seed, max_depth);
            require(spec.node_count() <= kMaxNodes, "generated formula exceeds kMaxNodes");
            require(depth_of(spec.root()) <= limit, "generated formula exceeds the depth limit");
            (void)spec.evaluate(features);
        }
    }
}

/* {
  "責務": {"test_generator_determinism": "同じ種には同じ式、別の種には概ね別の式が生成されることを確かめる"},
  "処理": [
    "同じ種を2回作り、正規形が一致することを確かめる",
    "多数の種で作り、異なる正規形が十分に出ることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "同じ種で違う式が出た時、または多様性が不足した時"}
} */
void test_generator_determinism() {
    for (std::uint64_t seed = 0; seed < 50; ++seed) {
        require(generate_random_formula(seed, 6).canonical_text() == generate_random_formula(seed, 6).canonical_text(),
                "same seed must give the same formula");
    }
    std::set<std::string> distinct;
    for (std::uint64_t seed = 0; seed < 200; ++seed)
        distinct.insert(generate_random_formula(seed, 6).canonical_text());
    require(distinct.size() >= 100, "generator must produce enough distinct formulas");
}

/* {
  "責務": {"test_generator_rejects_zero_depth": "最大深さが0の生成要求を拒否することを確かめる"},
  "処理": ["最大深さ0で生成し、invalid_argumentが出ることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "拒否されなかった時"}
} */
void test_generator_rejects_zero_depth() {
    bool rejected = false;
    try {
        (void)generate_random_formula(1, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "max_depth 0 must be rejected");
}

/* {
  "責務": {"test_archive_deduplicates_and_records_lineage": "正規形で重複を除き、親と世代を記録することを確かめる"},
  "処理": [
    "可換な演算の並びを変えた式が重複と判定されることを確かめる",
    "親を指定した追加で世代が1増えることを確かめる",
    "範囲外の親と添字を拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "重複判定・系譜・範囲の検査が期待と違う時"}
} */
void test_archive_deduplicates_and_records_lineage() {
    const auto leaf = [](const Op op) {
        Node node;
        node.op = op;
        return node;
    };
    Node first_root;
    first_root.op = Op::Add;
    first_root.children = {leaf(Op::Constant), leaf(Op::Constant)};
    first_root.children[0].constant = 1.0;
    first_root.children[1].constant = 2.0;
    Node swapped_root = first_root;
    std::swap(swapped_root.children[0], swapped_root.children[1]);

    FormulaArchive archive;
    const auto root = archive.insert(FormulaSpec(first_root), {});
    require(root.inserted && root.index == 0, "first formula must be inserted at index 0");
    const auto duplicate = archive.insert(FormulaSpec(swapped_root), {});
    require(!duplicate.inserted && duplicate.index == 0, "commuted formula must be a duplicate");
    require(archive.size() == 1, "duplicate must not grow the archive");
    require(archive.at(0).generation == 0, "root formula must be generation 0");

    Node child_root;
    child_root.op = Op::Max;
    child_root.children = {leaf(Op::Feature), leaf(Op::Feature)};
    child_root.children[0].op = Op::Feature;
    child_root.children[0].feature = kadoka::formula_search::Feature::Q;
    child_root.children[1].op = Op::Feature;
    child_root.children[1].feature = kadoka::formula_search::Feature::P;
    const auto child = archive.insert(FormulaSpec(child_root), {root.index});
    require(child.inserted && child.index == 1, "child formula must be inserted at index 1");
    require(archive.at(child.index).generation == 1, "child of generation 0 must be generation 1");
    require(archive.at(child.index).parent_indices == std::vector<std::size_t>{0}, "parent must be recorded");
    require(archive.find(archive.at(1).canonical_text) == std::optional<std::size_t>{1}, "find must return the index");

    bool parent_rejected = false;
    try {
        (void)archive.insert(FormulaSpec(child_root), {99});
    } catch (const std::out_of_range&) {
        parent_rejected = true;
    }
    require(parent_rejected, "out-of-range parent must be rejected");

    bool index_rejected = false;
    try {
        (void)archive.at(archive.size());
    } catch (const std::out_of_range&) {
        index_rejected = true;
    }
    require(index_rejected, "out-of-range index must be rejected");
}

/* {
  "責務": {"test_archive_with_generated_formulas": "生成した式を正規形で重複除きして保存できることを確かめる"},
  "処理": [
    "多数の種から式を作ってarchiveに入れる",
    "保存数が種の数以下で、すべての正規形が1件ずつ索引されることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "索引が一致しない時"}
} */
void test_archive_with_generated_formulas() {
    FormulaArchive archive;
    for (std::uint64_t seed = 0; seed < 300; ++seed)
        (void)archive.insert(generate_random_formula(seed, 6), {});
    require(archive.size() >= 100 && archive.size() <= 300, "archive size must match distinct formulas");
    for (std::size_t index = 0; index < archive.size(); ++index) {
        const ArchiveEntry& entry = archive.at(index);
        require(archive.find(entry.canonical_text) == std::optional<std::size_t>{index},
                "every stored formula must be found by its canonical text");
    }
}

} // namespace

int main() {
    try {
        test_generator_bounds();
        test_generator_determinism();
        test_generator_rejects_zero_depth();
        test_archive_deduplicates_and_records_lineage();
        test_archive_with_generated_formulas();
    } catch (const std::exception& error) {
        std::cerr << "formula_archive_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "formula_archive_test passed\n";
    return 0;
}
