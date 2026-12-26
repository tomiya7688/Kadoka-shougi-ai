#include "kadoka/merry_slime/fixed_router.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

using kadoka::merry_slime::FixedRouterRule;
using kadoka::merry_slime::PositionDiagnosis;
using kadoka::merry_slime::route_fixed_rule;
using kadoka::merry_slime::RouteReason;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_rule: 試験用の固定 rule を作る（閾値は仮の値（#443））],
//   処理: [1: 利用可能時間の下限を100ミリ秒、明確な上位差の閾値を0.5とする（仮の値（#443））],
//   引数: [なし],
//   戻り値: [rule: 試験用の固定 rule],
//   副作用: [なし],
//   エラー: [なし]
// }
FixedRouterRule make_rule() {
    return FixedRouterRule{100.0, 0.5}; // 仮の値（#443）
}

// {
//   責務: [make_diagnosis: 追加計算が必要になりうる既定の局面診断を作る],
//   処理: [1: 合法手5手、強制手でない、証明なし、利用可能時間1000ミリ秒、上位差0.1を設定する],
//   引数: [なし],
//   戻り値: [diagnosis: 局面診断],
//   副作用: [なし],
//   エラー: [なし]
// }
PositionDiagnosis make_diagnosis() {
    PositionDiagnosis diagnosis;
    diagnosis.legal_move_count = 5;
    diagnosis.forced = false;
    diagnosis.available_ms = 1000.0;
    diagnosis.top_gap = 0.1;
    diagnosis.proof_found = false;
    return diagnosis;
}

// {
//   責務: [test_priority_and_reasons: 強制手・証明・時間・上位差の各判定と、判定の優先順位を検証する],
//   処理: [1: 既定の局面は接近した上位差として追加計算を呼ぶ] [2: 強制手・証明・時間不足は呼ばない]
//         [3: 上位差が無い時は呼ぶ] [4: 明確な上位差は呼ばない] [5: 強制手と証明が両立する時は強制手を理由にする],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と異なる時は runtime_error]
// }
void test_priority_and_reasons() {
    const auto rule = make_rule();

    auto close = route_fixed_rule(make_diagnosis(), rule);
    require(close.call_extra_experts && close.reason == RouteReason::close_gap, "close gap must call extra experts");

    auto forced = make_diagnosis();
    forced.forced = true;
    auto forced_decision = route_fixed_rule(forced, rule);
    require(!forced_decision.call_extra_experts && forced_decision.reason == RouteReason::forced_move,
            "forced move must not call extra experts");

    auto proven = make_diagnosis();
    proven.proof_found = true;
    auto proven_decision = route_fixed_rule(proven, rule);
    require(!proven_decision.call_extra_experts && proven_decision.reason == RouteReason::proven,
            "proven move must not call extra experts");

    auto short_time = make_diagnosis();
    short_time.available_ms = 99.0; // 仮の値（#443）
    auto short_decision = route_fixed_rule(short_time, rule);
    require(!short_decision.call_extra_experts && short_decision.reason == RouteReason::insufficient_time,
            "short time must not call extra experts");

    auto unknown = make_diagnosis();
    unknown.top_gap = std::nullopt;
    auto unknown_decision = route_fixed_rule(unknown, rule);
    require(unknown_decision.call_extra_experts && unknown_decision.reason == RouteReason::unknown_gap,
            "unknown gap must call extra experts");

    auto clear = make_diagnosis();
    clear.top_gap = 0.5; // 仮の値（#443）
    auto clear_decision = route_fixed_rule(clear, rule);
    require(!clear_decision.call_extra_experts && clear_decision.reason == RouteReason::clear_gap,
            "clear gap at the threshold must not call extra experts");

    auto both = make_diagnosis();
    both.forced = true;
    both.proof_found = true;
    auto both_decision = route_fixed_rule(both, rule);
    require(both_decision.reason == RouteReason::forced_move, "forced move must take priority over proof");

    auto boundary = make_diagnosis();
    boundary.available_ms = 100.0; // 仮の値（#443）
    auto boundary_decision = route_fixed_rule(boundary, rule);
    require(boundary_decision.call_extra_experts && boundary_decision.reason == RouteReason::close_gap,
            "available time equal to the minimum must not be treated as short");
}

// {
//   責務: [test_invalid_rules: 閾値が非有限または負の時に拒否することを検証する],
//   処理: [1: 負の利用可能時間の下限を拒否する] [2: NaNの明確な上位差の閾値を拒否する] [3: 負の明確な上位差の閾値を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と異なる時は runtime_error]
// }
void test_invalid_rules() {
    bool threw = false;
    try {
        route_fixed_rule(make_diagnosis(), FixedRouterRule{-1.0, 0.5}); // 仮の値（#443）
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "negative min_available_ms must be rejected");

    threw = false;
    try {
        route_fixed_rule(make_diagnosis(), FixedRouterRule{100.0, std::numeric_limits<double>::quiet_NaN()});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "NaN clear_gap must be rejected");

    threw = false;
    try {
        route_fixed_rule(make_diagnosis(), FixedRouterRule{100.0, -0.5}); // 仮の値（#443）
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "negative clear_gap must be rejected");
}

} // namespace

int main() {
    try {
        test_priority_and_reasons();
        test_invalid_rules();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_merry_slime_fixed_router_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_merry_slime_fixed_router_test passed\n";
    return 0;
}
