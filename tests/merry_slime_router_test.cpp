#include "kadoka/merry_slime/fixed_router.hpp"

#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

using kadoka::merry_slime::FixedRouterConfig;
using kadoka::merry_slime::PositionDiagnosis;
using kadoka::merry_slime::route_fixed;
using kadoka::merry_slime::RouteAction;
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
//   責務: [make_config: 試験用の閾値を作る],
//   処理: [1: 利用可能時間の下限を100msとし、僅差の閾値を20とする],
//   引数: [なし],
//   戻り値: [config: 試験用の閾値],
//   副作用: [なし],
//   エラー: [なし]
// }
FixedRouterConfig make_config() {
    return FixedRouterConfig{100.0, 20.0};
}

// {
//   責務: [make_diagnosis: 試験用の局面診断を作る。明確な差・十分な時間・証明なし・合法手多数の既定値を持つ],
//   処理: [1: 合法手数を30、利用可能時間を500ms、上位差を200とする],
//   引数: [なし],
//   戻り値: [diagnosis: 試験用の局面診断],
//   副作用: [なし],
//   エラー: [なし]
// }
PositionDiagnosis make_diagnosis() {
    PositionDiagnosis diagnosis;
    diagnosis.legal_move_count = 30;
    diagnosis.forced = false;
    diagnosis.available_ms = 500.0;
    diagnosis.top_gap = 200.0;
    diagnosis.proof_found = false;
    return diagnosis;
}

// {
//   責務: [test_priority_order: 判定の順序（強制・証明・時間・未知・僅差・明確）と、各理由の決定を検証する],
//   処理: [1: 各条件を1つずつ当てて理由と決定を確かめる] [2: 複数の条件が重なる時は先の順序の理由を返すことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と異なる場合 runtime_error]
// }
void test_priority_order() {
    const FixedRouterConfig config = make_config();

    PositionDiagnosis forced = make_diagnosis();
    forced.forced = true;
    forced.proof_found = true;
    forced.available_ms = 0.0;
    forced.top_gap = std::nullopt;
    const auto forced_decision = route_fixed(forced, config);
    require(forced_decision.reason == RouteReason::Forced, "forced must take priority");
    require(forced_decision.action == RouteAction::SkipExtra, "forced must skip extra experts");

    PositionDiagnosis proof = make_diagnosis();
    proof.proof_found = true;
    proof.available_ms = 0.0;
    proof.top_gap = std::nullopt;
    const auto proof_decision = route_fixed(proof, config);
    require(proof_decision.reason == RouteReason::ProofFound, "a verified proof must take priority over time");
    require(proof_decision.action == RouteAction::SkipExtra, "a verified proof must skip extra experts");

    PositionDiagnosis short_time = make_diagnosis();
    short_time.available_ms = 99.0;
    short_time.top_gap = std::nullopt;
    const auto time_decision = route_fixed(short_time, config);
    require(time_decision.reason == RouteReason::InsufficientTime, "time below the minimum must skip");
    require(time_decision.action == RouteAction::SkipExtra, "insufficient time must skip extra experts");

    PositionDiagnosis unknown = make_diagnosis();
    unknown.top_gap = std::nullopt;
    const auto unknown_decision = route_fixed(unknown, config);
    require(unknown_decision.reason == RouteReason::UnknownGap, "missing gap must call extra experts");
    require(unknown_decision.action == RouteAction::CallExtra, "unknown gap must call extra experts");

    PositionDiagnosis close = make_diagnosis();
    close.top_gap = 20.0;
    const auto close_decision = route_fixed(close, config);
    require(close_decision.reason == RouteReason::CloseGap, "gap equal to the threshold must count as close");
    require(close_decision.action == RouteAction::CallExtra, "close gap must call extra experts");

    PositionDiagnosis clear = make_diagnosis();
    clear.top_gap = 20.5;
    const auto clear_decision = route_fixed(clear, config);
    require(clear_decision.reason == RouteReason::ClearGap, "gap above the threshold must be clear");
    require(clear_decision.action == RouteAction::SkipExtra, "clear gap must skip extra experts");
}

// {
//   責務: [test_boundaries: 境界値（利用可能時間の下限と同値、僅差の閾値と同値、上位差0）を検証する],
//   処理: [1: 利用可能時間がちょうど下限なら時間不足ではないことを確かめる] [2: 上位差0は僅差として扱うことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と異なる場合 runtime_error]
// }
void test_boundaries() {
    const FixedRouterConfig config = make_config();

    PositionDiagnosis at_minimum = make_diagnosis();
    at_minimum.available_ms = 100.0;
    at_minimum.top_gap = 200.0;
    require(route_fixed(at_minimum, config).reason == RouteReason::ClearGap,
            "available time equal to the minimum must not be treated as insufficient");

    PositionDiagnosis zero_gap = make_diagnosis();
    zero_gap.top_gap = 0.0;
    require(route_fixed(zero_gap, config).action == RouteAction::CallExtra, "a zero gap must count as close");
}

// {
//   責務: [test_invalid_inputs: 不正な閾値と不正な診断値（非有限・負）が invalid_argument で拒否されることを検証する],
//   処理: [1: 閾値の非有限・負を拒否する] [2: 診断の利用可能時間の非有限・負を拒否する] [3: 上位差の非有限・負を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [拒否されなければ runtime_error]
// }
void test_invalid_inputs() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const PositionDiagnosis base = make_diagnosis();

    const FixedRouterConfig bad_min_time[] = {{nan, 20.0}, {-1.0, 20.0}, {inf, 20.0}};
    for (const auto& config : bad_min_time) {
        bool rejected = false;
        try {
            (void)route_fixed(base, config);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid min_available_ms must be rejected");
    }

    const FixedRouterConfig bad_gap_threshold[] = {{100.0, nan}, {100.0, -0.5}, {100.0, inf}};
    for (const auto& config : bad_gap_threshold) {
        bool rejected = false;
        try {
            (void)route_fixed(base, config);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid close_gap_threshold must be rejected");
    }

    PositionDiagnosis bad_time = base;
    bad_time.available_ms = nan;
    bool rejected_time = false;
    try {
        (void)route_fixed(bad_time, make_config());
    } catch (const std::invalid_argument&) {
        rejected_time = true;
    }
    require(rejected_time, "non-finite available_ms must be rejected");

    PositionDiagnosis negative_gap = base;
    negative_gap.top_gap = -1.0;
    bool rejected_gap = false;
    try {
        (void)route_fixed(negative_gap, make_config());
    } catch (const std::invalid_argument&) {
        rejected_gap = true;
    }
    require(rejected_gap, "negative top_gap must be rejected");
}

} // namespace

int main() {
    try {
        test_priority_order();
        test_boundaries();
        test_invalid_inputs();
    } catch (const std::exception& error) {
        std::cerr << "merry_slime_router_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_router_test passed\n";
    return 0;
}
