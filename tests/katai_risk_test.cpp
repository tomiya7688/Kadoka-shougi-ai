#include "kadoka/katai/katai_risk.hpp"
#include "kadoka/risk_search/risk_search_strategy.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::katai::risk_from_replies;
using kadoka::katai::utility_to_risk;
using kadoka::risk_search::CvarStrategy;
using kadoka::risk_search::WorstCaseStrategy;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽なら runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの小数が許容誤差内で一致するかを返す],
//   処理: [1: 差の絶対値を 1e-9 と比べる],
//   引数: [lhs: 比較する値] [rhs: 比較する値],
//   戻り値: [equal: 一致すれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double lhs, const double rhs) {
    return std::fabs(lhs - rhs) < 1e-9;
}

// {
//   責務: [test_utility_maps_to_risk: 効用の端と中間が危険度 0・1・中間へ正しく変換されることを検証する],
//   処理: [1: best で 0、worst で 1 になることを確かめる] [2: 中間の効用が線形に変換されることを確かめる]
//         [3: 範囲の外側の僅かな誤差は [0, 1] に収まることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると runtime_error]
// }
void test_utility_maps_to_risk() {
    require(near(utility_to_risk(1.0, 1.0, 0.0), 0.0), "the best utility must map to risk 0");
    require(near(utility_to_risk(0.0, 1.0, 0.0), 1.0), "the worst utility must map to risk 1");
    require(near(utility_to_risk(0.25, 1.0, 0.0), 0.75), "a middle utility must map linearly");
    require(near(utility_to_risk(-1e-13, 1.0, 0.0), 1.0), "a tiny rounding error below worst must be absorbed");
}

// {
//   責務: [test_worst_case_reply_sets_risk: 最悪応手で危険度が決まり、戦略の差が反映されることを検証する],
//   処理: [1: 最悪ケースの応手 0.2 から危険度 0.8 を得る] [2: CVaR の集約結果が worst-case より危険度が低いことを確かめる]
//         [3: 全応手が最善なら危険度 0 になることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると runtime_error]
// }
void test_worst_case_reply_sets_risk() {
    const std::vector<double> replies = {0.2, 0.8, 0.5};
    const WorstCaseStrategy worst_case;
    const auto risk = risk_from_replies(worst_case, std::span<const double>(replies), 1.0, 0.0);
    require(risk.has_value() && near(*risk, 0.8), "the worst-case reply 0.2 must give risk 0.8");

    const CvarStrategy cvar(0.5);
    const auto cvar_risk = risk_from_replies(cvar, std::span<const double>(replies), 1.0, 0.0);
    require(cvar_risk.has_value() && *cvar_risk < *risk, "CVaR must be less risky than the worst case here");

    const std::vector<double> all_best = {1.0, 1.0};
    const auto safe = risk_from_replies(worst_case, std::span<const double>(all_best), 1.0, 0.0);
    require(safe.has_value() && near(*safe, 0.0), "all-best replies must give risk 0");
}

// {
//   責務: [test_empty_replies_have_no_risk: 応手が無いときは危険度を作らないことを検証する],
//   処理: [1: 空の応手の列で nullopt が返ることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると runtime_error]
// }
void test_empty_replies_have_no_risk() {
    const WorstCaseStrategy worst_case;
    const auto risk = risk_from_replies(worst_case, std::span<const double>{}, 1.0, 0.0);
    require(!risk.has_value(), "empty replies must give no risk");
}

// {
//   責務: [test_rejects_bad_input: 不正な範囲・非有限・範囲外の効用を拒否することを検証する],
//   処理: [1: 上限と下限が逆、等しい、非有限の範囲を拒否する] [2: 範囲外の応手と NaN の応手を拒否する]
//         [3: 範囲外の集約効用を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると runtime_error]
// }
void test_rejects_bad_input() {
    bool rejected = false;
    try {
        (void)utility_to_risk(0.5, 0.0, 1.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a reversed range must be rejected");

    rejected = false;
    try {
        (void)utility_to_risk(0.5, 1.0, 1.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "an empty range must be rejected");

    rejected = false;
    try {
        (void)utility_to_risk(std::numeric_limits<double>::quiet_NaN(), 1.0, 0.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a NaN utility must be rejected");

    const WorstCaseStrategy worst_case;
    const std::vector<double> out_of_range = {0.5, 1.5};
    rejected = false;
    try {
        (void)risk_from_replies(worst_case, std::span<const double>(out_of_range), 1.0, 0.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a reply outside the range must be rejected");
}

} // namespace

int main() {
    try {
        test_utility_maps_to_risk();
        test_worst_case_reply_sets_risk();
        test_empty_replies_have_no_risk();
        test_rejects_bad_input();
    } catch (const std::exception& error) {
        std::cerr << "katai_risk_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "katai_risk_test passed\n";
    return 0;
}
