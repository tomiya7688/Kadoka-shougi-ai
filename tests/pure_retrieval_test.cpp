#undef NDEBUG
#include "kadoka/pure_retrieval/feature_memory.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <vector>

using kadoka::pure_retrieval::DistanceMetric;
using kadoka::pure_retrieval::feature_distance;
using kadoka::pure_retrieval::FeatureMemory;
using kadoka::pure_retrieval::SearchHit;
using kadoka::pure_retrieval::validate_search_request;
using kadoka::pure_retrieval::verify_search_result;

namespace {

// 関数が invalid_argument を投げることを確かめる。
template <typename Action> void expect_invalid(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

// 距離の値が期待値と一致することを確かめる（浮動小数点は厳密一致で扱える整数値のみ使う）。
void check_distance_values() {
    const std::vector<double> a{1.0, 2.0, 3.0};
    const std::vector<double> b{4.0, -1.0, 0.5};
    // 内積は 4 - 2 + 1.5 = 3.5 なので距離は -3.5。
    assert(feature_distance(a, b, DistanceMetric::kInnerProduct) == -3.5);
    // 二乗距離は 9 + 9 + 6.25 = 24.25。
    assert(feature_distance(a, b, DistanceMetric::kEuclidean) == 24.25);
    assert(feature_distance(a, a, DistanceMetric::kEuclidean) == 0.0);
    expect_invalid([&] { (void)feature_distance(a, std::vector<double>{1.0}, DistanceMetric::kEuclidean); });
}

// 登録順の番号・距離の小さい順・同点の登録順が守られることを確かめる。
void check_topk_order_and_ties() {
    FeatureMemory memory(2);
    assert(memory.add({0.0, 0.0}) == 0); // 原点。
    assert(memory.add({1.0, 0.0}) == 1); // 距離 1。
    assert(memory.add({0.0, 1.0}) == 2); // 距離 1（同点。登録順で後）。
    assert(memory.add({5.0, 5.0}) == 3); // 遠い。
    assert(memory.add({1.0, 0.0}) == 4); // 1 と同じ値（同点。登録順で後）。

    const auto hits = memory.search({0.0, 0.0}, 4, DistanceMetric::kEuclidean);
    assert(hits.size() == 4);
    assert(hits[0].index == 0 && hits[0].distance == 0.0);
    assert(hits[1].index == 1 && hits[1].distance == 1.0);
    assert(hits[2].index == 2 && hits[2].distance == 1.0);
    assert(hits[3].index == 4 && hits[3].distance == 1.0);
    assert(verify_search_result(hits, 4, memory.size()));

    // 登録数より大きい k は登録数の件数を返す。
    const auto all = memory.search({0.0, 0.0}, 100, DistanceMetric::kEuclidean);
    assert(all.size() == memory.size());
    assert(verify_search_result(all, 100, memory.size()));
}

// 内積は大きいほど近いとして上位に出ることを確かめる。
void check_inner_product_ranking() {
    FeatureMemory memory(2);
    memory.add({1.0, 0.0});  // 内積 1。
    memory.add({3.0, 3.0});  // 内積 6。
    memory.add({-2.0, 0.0}); // 内積 -2。
    const auto hits = memory.search({1.0, 1.0}, 2, DistanceMetric::kInnerProduct);
    assert(hits.size() == 2);
    assert(hits[0].index == 1 && hits[0].distance == -6.0);
    assert(hits[1].index == 0 && hits[1].distance == -1.0);
    assert(verify_search_result(hits, 2, memory.size()));
}

// 次元・有限性・件数・空の Memory の扱いを確かめる。
void check_validation() {
    expect_invalid([] { FeatureMemory(0); });

    FeatureMemory memory(2);
    expect_invalid([&] { memory.add({1.0}); });
    expect_invalid([&] { memory.add({1.0, std::numeric_limits<double>::quiet_NaN()}); });
    expect_invalid([&] { memory.add({std::numeric_limits<double>::infinity(), 0.0}); });
    assert(memory.size() == 0);

    // 空の Memory の検索は空の結果を返す。
    const auto empty = memory.search({0.0, 0.0}, 3, DistanceMetric::kEuclidean);
    assert(empty.empty());
    assert(verify_search_result(empty, 3, 0));

    expect_invalid([&] { (void)memory.search({0.0, 0.0}, 0, DistanceMetric::kEuclidean); });
    expect_invalid([&] { (void)memory.search({0.0}, 1, DistanceMetric::kEuclidean); });
    expect_invalid(
        [&] { (void)memory.search({std::numeric_limits<double>::infinity(), 0.0}, 1, DistanceMetric::kEuclidean); });
    expect_invalid([] { validate_search_request({0.0, 0.0}, 2, 0); });
    validate_search_request({0.0, 0.0}, 2, 1);
}

// オーバーフローで距離が無限大になる場合は range_error で拒否することを確かめる。
void check_overflow_rejected() {
    FeatureMemory memory(1);
    memory.add({1e200});
    bool rejected = false;
    try {
        // 差 2e200 の二乗は double の範囲を超えて無限大になる。
        (void)memory.search({-1e200}, 1, DistanceMetric::kEuclidean);
    } catch (const std::range_error&) {
        rejected = true;
    }
    assert(rejected);
}

// verify_search_result が契約違反の結果を拒否することを確かめる。
void check_result_verification() {
    const std::vector<SearchHit> sorted{{0, 0.0}, {2, 1.0}, {1, 1.0}};
    assert(!verify_search_result(sorted, 3, 3)); // 同点で index が逆順。

    const std::vector<SearchHit> unsorted{{0, 2.0}, {1, 1.0}};
    assert(!verify_search_result(unsorted, 2, 2)); // 距離が昇順でない。

    const std::vector<SearchHit> duplicated{{0, 1.0}, {0, 1.0}};
    assert(!verify_search_result(duplicated, 2, 2)); // 同じ番号が重複。

    const std::vector<SearchHit> out_of_range{{5, 1.0}};
    assert(!verify_search_result(out_of_range, 1, 2)); // 登録数を超える番号。

    const std::vector<SearchHit> non_finite{{0, std::numeric_limits<double>::quiet_NaN()}};
    assert(!verify_search_result(non_finite, 1, 1)); // 非有限の距離。

    const std::vector<SearchHit> too_few{{0, 1.0}};
    assert(!verify_search_result(too_few, 2, 2)); // 件数が min(k, 登録数) と合わない。

    assert(!verify_search_result(sorted, 0, 3)); // k が 0。
}

} // namespace

int main() {
    check_distance_values();
    check_topk_order_and_ties();
    check_inner_product_ranking();
    check_validation();
    check_overflow_rejected();
    check_result_verification();
    return 0;
}
