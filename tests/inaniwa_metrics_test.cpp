#include "kadoka/inaniwa/inaniwa_metrics.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

using namespace kadoka::inaniwa;

int g_failures = 0;

/*
{
  "責務": {"check": "条件が偽なら失敗を数えて表示する"},
  "処理": ["条件を確認する", "偽なら失敗数を増やし、行番号を表示する"],
  "引数": {"ok": "検査結果", "line": "呼び出し元の行番号"},
  "戻り値": {},
  "副作用": {"g_failures": "失敗した場合に加算する"}
}
*/
void check(bool ok, int line) {
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "失敗: 行 %d\n", line);
    }
}

#define CHECK(expr) check((expr), __LINE__)

/*
{
  "責務": {"near": "2つの実数がほぼ等しいかを判定する"},
  "処理": ["差の絶対値が許容差以下か確認する"],
  "引数": {"a": "比較する値", "b": "比較する値", "tol": "許容差"},
  "戻り値": {"equal": "ほぼ等しければtrue"}
}
*/
bool near(double a, double b, double tol = 1e-9) {
    return std::fabs(a - b) <= tol;
}

/*
{
  "責務": {"throws_invalid": "処理が invalid_argument を投げるかを判定する"},
  "処理": ["処理を実行する", "invalid_argument なら true を返す", "例外が無ければ false を返す"],
  "引数": {"fn": "検査する処理"},
  "戻り値": {"thrown": "invalid_argument が投げられたならtrue"}
}
*/
template <typename Fn> bool throws_invalid(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": {"affinity_features": "テスト用の基準となる特徴量を作る"},
  "戻り値": {"features": "全特徴が0.5の特徴量"}
}
*/
InaniwaFeatures half_features() {
    InaniwaFeatures f;
    f.pawn_line_preservation = 0.5;
    f.low_rank_compactness = 0.5;
    f.waiting_availability = 0.5;
    f.opponent_break_availability = 0.5;
    f.king_exposure = 0.5;
    f.long_range_penetration_risk = 0.5;
    return f;
}

void test_affinity() {
    /* 全特徴が0.5なら、重みに関係なく0.5になる。 */
    CHECK(near(inaniwa_affinity(half_features()), 0.5));

    /* 良い特徴をすべて1、悪い特徴をすべて0にすると最大の1になる。 */
    InaniwaFeatures best;
    best.pawn_line_preservation = 1.0;
    best.low_rank_compactness = 1.0;
    best.waiting_availability = 1.0;
    best.opponent_break_availability = 0.0;
    best.king_exposure = 0.0;
    best.long_range_penetration_risk = 0.0;
    CHECK(near(inaniwa_affinity(best), 1.0));

    /* 逆の極端は0になる。 */
    InaniwaFeatures worst;
    worst.pawn_line_preservation = 0.0;
    worst.low_rank_compactness = 0.0;
    worst.waiting_availability = 0.0;
    worst.opponent_break_availability = 1.0;
    worst.king_exposure = 1.0;
    worst.long_range_penetration_risk = 1.0;
    CHECK(near(inaniwa_affinity(worst), 0.0));

    /* 重みを変えると、重い特徴の寄与が増える。 */
    InaniwaFeatures f = half_features();
    f.pawn_line_preservation = 1.0;
    AffinityWeights w;
    w.pawn_line = 3.0;
    /* 歩の線だけ1で重み3、他は0.5で重み1 → (3*1 + 5*0.5) / 8 = 0.6875 */
    CHECK(near(inaniwa_affinity(f, w), 0.6875));

    /* 範囲外、非有限、負の重み、合計0は拒否する。 */
    InaniwaFeatures bad = half_features();
    bad.king_exposure = 1.5;
    CHECK(throws_invalid([&] { static_cast<void>(inaniwa_affinity(bad)); }));
    bad.king_exposure = std::numeric_limits<double>::quiet_NaN();
    CHECK(throws_invalid([&] { static_cast<void>(inaniwa_affinity(bad)); }));
    AffinityWeights neg;
    neg.waiting = -1.0;
    CHECK(throws_invalid([&] { static_cast<void>(inaniwa_affinity(half_features(), neg)); }));
    AffinityWeights zero{0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    CHECK(throws_invalid([&] { static_cast<void>(inaniwa_affinity(half_features(), zero)); }));
}

void test_waiting_reserve() {
    CHECK(waiting_reserve(2, 3, 4) == 9);
    CHECK(waiting_reserve(0, 0, 0) == 0);
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    CHECK(throws_invalid([&] { static_cast<void>(waiting_reserve(max, 1, 0)); }));
    CHECK(waiting_reserve(max, 0, 0) == max);
}

void test_repetition_farming() {
    const std::vector<std::uint64_t> cycle{1, 2, 1, 2, 1};
    /* 同じ局面が3回出れば往復とみなす（既定値）。 */
    CHECK(is_repetition_farming(cycle));
    /* 下限を4にすると、3回では往復とみなさない。 */
    CHECK(!is_repetition_farming(cycle, 4));
    /* 全て異なる局面は往復ではない。 */
    const std::vector<std::uint64_t> distinct{1, 2, 3, 4, 5};
    CHECK(!is_repetition_farming(distinct));
    /* 空の列は往復ではない。 */
    CHECK(!is_repetition_farming(std::span<const std::uint64_t>{}));
    /* 下限が2未満は拒否する。 */
    CHECK(throws_invalid([&] { static_cast<void>(is_repetition_farming(cycle, 1)); }));
}

void test_break_responsibility() {
    /* 相手に待機も改善も無く、自分に待機が多いなら打開責任は相手にある（score は正）。 */
    BreakInputs push_on_opponent;
    push_on_opponent.opponent_waiting_moves = 0;
    push_on_opponent.opponent_safe_improvements = 0;
    push_on_opponent.self_waiting_moves = 10;
    const BreakResponsibilityResult a = estimate_break_responsibility(push_on_opponent);
    CHECK(a.score > 0.0);
    CHECK(a.opponent_burden > a.self_burden);
    CHECK(a.opponent_burden > 0.0 && a.opponent_burden <= 1.0);
    CHECK(a.self_burden > 0.0 && a.self_burden <= 1.0);

    /* 立場を入れ替えると、打開責任は自分へ戻る（score は負）。 */
    BreakInputs reversed;
    reversed.opponent_waiting_moves = 10;
    reversed.self_waiting_moves = 0;
    reversed.self_structure_decay = 2;
    const BreakResponsibilityResult b = estimate_break_responsibility(reversed);
    CHECK(b.score < 0.0);

    /* 相手の攻撃準備は自分の負担を増やし、打開責任を相手から遠ざける。 */
    BreakInputs with_threat = push_on_opponent;
    with_threat.opponent_attack_preparations = 20;
    CHECK(estimate_break_responsibility(with_threat).score < a.score);

    /* 入力が全て0でも分母は1以上で、値は有限になる。 */
    const BreakResponsibilityResult zero = estimate_break_responsibility(BreakInputs{});
    CHECK(std::isfinite(zero.score));
    CHECK(near(zero.opponent_burden, 1.0));
    CHECK(near(zero.self_burden, 1.0));
}

void test_forced_commitment() {
    ForcedCommitmentCounts counts;
    counts.irreversible_pawn_pushes = 2;
    counts.sacrifices = 1;
    counts.structure_weakenings = 3;
    counts.king_exposures = 0;
    counts.overextensions = 4;
    /* 既定の重み1.0なら内訳の合計と一致する。 */
    CHECK(near(forced_commitment(counts), 10.0));

    ForcedCommitmentWeights w;
    w.sacrifices = 0.5;
    /* 犠牲だけ0.5倍されるので 2+0.5+3+0+4 = 9.5 */
    CHECK(near(forced_commitment(counts, w), 9.5));

    ForcedCommitmentWeights bad;
    bad.overextensions = -1.0;
    CHECK(throws_invalid([&] { static_cast<void>(forced_commitment(counts, bad)); }));
    CHECK(near(forced_commitment(ForcedCommitmentCounts{}), 0.0));
}

void test_counterattack() {
    CounterattackInputs in;
    in.opponent_overextension = 1.0;
    in.exposed_king = 0.5;
    in.exhausted_attackers = 0.5;
    in.tactical_gain = 0.5;
    in.identity_exit_cost = 0.25;
    /* 式どおり 1.0 + 0.5 + 0.5 + 0.5 - 0.25 = 2.25 */
    const CounterattackResult r = evaluate_counterattack(in);
    CHECK(near(r.score, 2.25));
    CHECK(r.triggered);

    /* 代償が大きいと起動しない。 */
    in.identity_exit_cost = 5.0;
    const CounterattackResult no = evaluate_counterattack(in);
    CHECK(near(no.score, -2.5));
    CHECK(!no.triggered);

    /* 閾値ちょうどは起動する。 */
    CounterattackInputs exact;
    exact.tactical_gain = 1.0;
    CHECK(evaluate_counterattack(exact, 1.0).triggered);
    CHECK(!evaluate_counterattack(exact, 1.0 + 1e-6).triggered);

    /* 負の入力、非有限の閾値は拒否する。 */
    CounterattackInputs negative;
    negative.exposed_king = -0.1;
    CHECK(throws_invalid([&] { static_cast<void>(evaluate_counterattack(negative)); }));
    CHECK(throws_invalid(
        [&] { static_cast<void>(evaluate_counterattack(exact, std::numeric_limits<double>::infinity())); }));
}

void test_exit_policy() {
    ExitInputs in;
    in.stay_value = 0.6;
    in.exit_value = 0.4;
    in.pwin = 0.7;
    in.tactical_safety = 0.9;
    in.pwin_floor = 0.5;
    in.safety_floor = 0.5;

    /* 下限を超え、維持の価値が高ければ維持する。 */
    const ExitResult stay = decide_exit(in);
    CHECK(stay.decision == ExitDecision::STAY);
    CHECK(stay.reason == ExitReason::STAY_VALUE_HIGHER);

    /* 解除の価値が高ければ解除する。 */
    in.exit_value = 0.8;
    const ExitResult exit_by_value = decide_exit(in);
    CHECK(exit_by_value.decision == ExitDecision::EXIT);
    CHECK(exit_by_value.reason == ExitReason::EXIT_VALUE_HIGHER);

    /* 同点は維持する。 */
    in.exit_value = in.stay_value;
    CHECK(decide_exit(in).decision == ExitDecision::STAY);

    /* Pwin の下限未満は、価値が高くても解除する（ハードな下限が優先）。 */
    in.stay_value = 100.0;
    in.exit_value = 0.0;
    in.pwin = 0.4;
    const ExitResult pwin_out = decide_exit(in);
    CHECK(pwin_out.decision == ExitDecision::EXIT);
    CHECK(pwin_out.reason == ExitReason::PWIN_FLOOR);

    /* TacticalSafety の下限未満も、解除を優先する。 */
    in.pwin = 0.9;
    in.tactical_safety = 0.1;
    const ExitResult safety_out = decide_exit(in);
    CHECK(safety_out.decision == ExitDecision::EXIT);
    CHECK(safety_out.reason == ExitReason::SAFETY_FLOOR);

    /* 範囲外の確率と非有限の価値は拒否する。 */
    ExitInputs bad = in;
    bad.pwin = 1.2;
    CHECK(throws_invalid([&] { static_cast<void>(decide_exit(bad)); }));
    bad = in;
    bad.stay_value = std::numeric_limits<double>::infinity();
    CHECK(throws_invalid([&] { static_cast<void>(decide_exit(bad)); }));
}

void test_loss_to_draw() {
    CHECK(near(loss_to_draw_conversion_rate(4, 1).value(), 0.25));
    CHECK(near(loss_to_draw_conversion_rate(3, 3).value(), 1.0));
    /* 負けが無ければ値は無い。 */
    CHECK(!loss_to_draw_conversion_rate(0, 0).has_value());
    /* 変換数が負け数を超えるのは拒否する。 */
    CHECK(throws_invalid([&] { static_cast<void>(loss_to_draw_conversion_rate(2, 3)); }));
}

void test_keys() {
    CHECK(time_control_key(TimeControl::NO_INCREMENT) == "no_increment");
    CHECK(time_control_key(TimeControl::INCREMENT) == "increment");
    CHECK(time_control_key(TimeControl::BYOYOMI) == "byoyomi");
    CHECK(time_control_key(TimeControl::FIXED_PER_MOVE) == "fixed_per_move");
    CHECK(time_control_key(TimeControl::LONG_TIME) == "long_time");
    CHECK(time_control_key(TimeControl::CON) == "con");
    CHECK(time_control_key(TimeControl::INFINITE) == "infinite");

    /* 由来の区分は互いに異なる名前を持つ（混ぜて扱わないため）。 */
    CHECK(provenance_key(Provenance::SOURCE_CONFIRMED) == "source_confirmed");
    CHECK(provenance_key(Provenance::RECONSTRUCTED) == "reconstructed");
    CHECK(provenance_key(Provenance::AI_GENERATED) == "ai_generated");

    CHECK(crop_state_key(CropState::FALLOW_FIELD) == "FALLOW_FIELD");
    CHECK(crop_state_key(CropState::FLAT_FIELD) == "FLAT_FIELD");
    CHECK(crop_state_key(CropState::WAITING) == "WAITING");
    CHECK(crop_state_key(CropState::DRY_SEASON) == "DRY_SEASON");
    CHECK(crop_state_key(CropState::CRACK_APPEARS) == "CRACK_APPEARS");
    CHECK(crop_state_key(CropState::BAD_HARVEST) == "BAD_HARVEST");
    CHECK(crop_state_key(CropState::STORM) == "STORM");
    CHECK(crop_state_key(CropState::COUNTERHARVEST) == "COUNTERHARVEST");
    CHECK(crop_state_key(CropState::ESCAPE_FIELD) == "ESCAPE_FIELD");
    CHECK(crop_state_key(CropState::DESCENDANT) == "DESCENDANT");
    CHECK(crop_state_key(CropState::OUTSIDE) == "OUTSIDE");
}

} /* namespace */

int main() {
    test_affinity();
    test_waiting_reserve();
    test_repetition_farming();
    test_break_responsibility();
    test_forced_commitment();
    test_counterattack();
    test_exit_policy();
    test_loss_to_draw();
    test_keys();
    if (g_failures != 0) {
        std::fprintf(stderr, "inaniwa_metrics: %d 件の失敗\n", g_failures);
        return 1;
    }
    std::printf("inaniwa_metrics: 全件成功\n");
    return 0;
}
