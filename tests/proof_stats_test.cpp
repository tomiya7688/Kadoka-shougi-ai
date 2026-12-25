#include "kadoka/proof_number/mcts_stats.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using kadoka::proof_number::backup;
using kadoka::proof_number::backup_path;
using kadoka::proof_number::mean_value;
using kadoka::proof_number::NodeType;
using kadoka::proof_number::value_for_side;
using kadoka::proof_number::VisitStats;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽なら runtime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "near: 2つの実数がほぼ等しいか確認する", "処理": ["1: 差の絶対値が 1e-12 以下なら真とする"], "引数": {"a": "比較する値", "b": "比較する値"}, "戻り値": {"equal": "ほぼ等しければ true"}, "副作用": "なし", "エラー": "なし"} */
bool near(double a, double b) {
    return std::fabs(a - b) <= 1e-12;
}

/* {"責務": "test_unvisited_has_no_mean: 未訪問の統計は平均を持たないことを確認する（推定値 0 を作らない）", "処理": ["1: 訪問回数 0 の統計で平均を求める", "2: 値が無いことを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_unvisited_has_no_mean() {
    const VisitStats stats;
    require(!mean_value(stats).has_value(), "未訪問の統計は平均を持たないべき");
}

/* {"責務": "test_value_for_side_flips_by_type: OR は根側視点の価値をそのまま、AND は符号を反転することを確認する", "処理": ["1: 根側視点の価値 0.5 と -0.25 を両方の手番で変換する", "2: 符号の有無を確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_value_for_side_flips_by_type() {
    require(near(value_for_side(0.5, NodeType::Or), 0.5), "OR は符号を変えないべき");
    require(near(value_for_side(0.5, NodeType::And), -0.5), "AND は符号を反転するべき");
    require(near(value_for_side(-0.25, NodeType::And), 0.25), "AND の負の価値は正になるべき");
}

/* {"責務": "test_backup_mean: 同じ節点への backup が訪問回数と平均を正しく更新することを確認する", "処理": ["1: 1.0 と 0.0 を backup する", "2: 訪問回数 2、平均 0.5 を確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_backup_mean() {
    VisitStats stats;
    backup(stats, 1.0);
    backup(stats, 0.0);
    require(stats.visits == 2, "訪問回数は 2 であるべき");
    const auto mean = mean_value(stats);
    require(mean.has_value() && near(*mean, 0.5), "平均は 0.5 であるべき");
}

/* {"責務": "test_backup_rejects_invalid_value: 有限でない値・範囲外の値を拒否し、統計を変えないことを確認する", "処理": ["1: NaN・無限大・1.5 を backup する", "2: 例外が出ることと、統計が変わらないことを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_backup_rejects_invalid_value() {
    VisitStats stats;
    backup(stats, 0.25);
    const VisitStats before = stats;
    const std::array<double, 3> invalid{std::numeric_limits<double>::quiet_NaN(),
                                        std::numeric_limits<double>::infinity(), 1.5};
    for (const double value : invalid) {
        bool thrown = false;
        try {
            backup(stats, value);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, "不正な価値は拒否されるべき");
        require(stats.visits == before.visits && near(stats.value_sum, before.value_sum),
                "拒否した backup は統計を変えないべき");
    }
}

/* {"責務": "test_backup_path_flips_per_side: 経路の backup が各節点の手番の視点へ直して加算し、同じ経路で根と相手の Q が符号反転することを確認する", "処理": ["1: OR・AND・OR の経路へ根側視点 0.5 を backup する", "2: 各節点の平均が 0.5, -0.5, 0.5 になることを確認する", "3: -0.5 を別の経路へ backup し、平均が 0 になることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_backup_path_flips_per_side() {
    const std::array<NodeType, 3> types{NodeType::Or, NodeType::And, NodeType::Or};
    std::array<VisitStats, 3> path{};
    backup_path(path, types, 0.5);
    require(near(*mean_value(path[0]), 0.5), "根（OR）の平均は 0.5 であるべき");
    require(near(*mean_value(path[1]), -0.5), "相手（AND）の平均は -0.5 であるべき");
    require(near(*mean_value(path[2]), 0.5), "根側の孫（OR）の平均は 0.5 であるべき");
    backup_path(path, types, -0.5);
    require(near(*mean_value(path[0]), 0.0), "根の平均は 0 であるべき");
    require(near(*mean_value(path[1]), 0.0), "相手の平均は 0 であるべき");
    for (const auto& stats : path)
        require(stats.visits == 2, "各節点の訪問回数は 2 であるべき");
}

/* {"責務": "test_backup_path_rejects_mismatch: 経路と手番の長さが違う時、または価値が不正な時に例外を送出し、経路を変えないことを確認する", "処理": ["1: 長さ不一致を backup する", "2: 不正な根側価値を backup する", "3: 両方で統計が変わらないことを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_backup_path_rejects_mismatch() {
    const std::array<NodeType, 2> types{NodeType::Or, NodeType::And};
    std::array<VisitStats, 3> path{};
    bool thrown = false;
    try {
        backup_path(path, types, 0.5);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "長さ不一致は拒否されるべき");
    for (const auto& stats : path)
        require(stats.visits == 0, "長さ不一致の経路は統計を変えないべき");

    const std::array<NodeType, 3> full{NodeType::Or, NodeType::And, NodeType::Or};
    thrown = false;
    try {
        backup_path(path, full, 2.0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "範囲外の価値は拒否されるべき");
    for (const auto& stats : path)
        require(stats.visits == 0, "不正な価値の経路は統計を変えないべき");
}

} // namespace

/* {"責務": "main: 統計 backup の試験を順に実行し、失敗があれば終了コードを 1 にする", "処理": ["1: 各試験を実行する", "2: 例外があれば理由を標準エラーへ出して 1 を返す", "3: 全て通れば OK を出して 0 を返す"], "引数": {}, "戻り値": {"exit_code": "0 は成功、1 は失敗"}, "副作用": "標準出力へ結果を書く", "エラー": "試験の例外は捕捉して終了コードへ変換する"} */
int main() {
    try {
        test_unvisited_has_no_mean();
        test_value_for_side_flips_by_type();
        test_backup_mean();
        test_backup_rejects_invalid_value();
        test_backup_path_flips_per_side();
        test_backup_path_rejects_mismatch();
    } catch (const std::exception& error) {
        std::cerr << "proof_stats_test: " << error.what() << '\n';
        return 1;
    }
    std::cout << "proof_stats_test passed\n";
    return 0;
}
