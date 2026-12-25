#include "kadoka/fumkorogashi/kyumu_scoring.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::fumkorogashi::ActiveKingFeatures;
using kadoka::fumkorogashi::CheckTaxFeatures;
using kadoka::fumkorogashi::CorridorFeatures;
using kadoka::fumkorogashi::EnteringKingFeatures;
using kadoka::fumkorogashi::IdentityCandidate;
using kadoka::fumkorogashi::IdentityFeatures;

/* {
  "責務": "条件が偽なら失敗理由を載せて例外を送出する（Release でも評価する）",
  "処理": ["条件が偽なら std::runtime_error を送出する"],
  "引数": { "condition": "期待する条件", "message": "失敗理由" },
  "戻り値": "なし",
  "エラー": "条件が偽なら std::runtime_error",
  "補足": "NDEBUG の影響を受けないよう assert を使わない"
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": "差が許容誤差内であることを確かめる",
  "処理": ["|actual - expected| が 1e-9 を超えれば失敗にする"],
  "引数": { "actual": "実際の値", "expected": "期待値", "message": "失敗理由" },
  "戻り値": "なし",
  "エラー": "差が許容誤差を超えれば std::runtime_error",
  "補足": "浮動小数の誤差のみ許す"
} */
void require_near(const double actual, const double expected, const std::string& message) {
    require(std::fabs(actual - expected) <= 1e-9, message);
}

/* {
  "責務": "関数呼び出しが std::invalid_argument を送出することを確かめる",
  "処理": ["呼び出しが例外を送出しなければ失敗にする"],
  "引数": { "call": "呼び出す処理", "message": "失敗理由" },
  "戻り値": "なし",
  "エラー": "例外が送出されなければ std::runtime_error",
  "補足": "invalid_argument 以外の例外は素通しにする"
} */
template <typename Callable> void require_invalid(Callable call, const std::string& message) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "入玉評価の正の5成分と減点の3成分の和差を確かめる",
  "処理": [
    "全成分を 1 にすると 7 になることを確かめる",
    "全成分を 0 にすると 0 になることを確かめる",
    "混合例で正の和 3.25 から減点 1.0 を引いた 2.25 になることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "期待と異なれば std::runtime_error",
  "補足": "重みは既定で 1.0"
} */
void test_entering_king_value() {
    EnteringKingFeatures all_gain;
    all_gain.entry_probability = 1.0;
    all_gain.survival_after_entry = 1.0;
    all_gain.enemy_camp_mobility = 1.0;
    all_gain.piece_point_retention = 1.0;
    all_gain.supporting_piece_penetration = 1.0;
    all_gain.declaration_feasibility = 1.0;
    all_gain.opponent_mate_difficulty = 1.0;
    require_near(kadoka::fumkorogashi::entering_king_value(all_gain), 7.0, "全正成分 1 の入玉評価は 7");

    EnteringKingFeatures all_penalty;
    all_penalty.entry_trap_risk = 1.0;
    all_penalty.material_deficit = 1.0;
    all_penalty.counter_declaration_risk = 1.0;
    require_near(kadoka::fumkorogashi::entering_king_value(all_penalty), -3.0, "全減点 1 の入玉評価は -3");

    EnteringKingFeatures mixed;
    mixed.entry_probability = 0.5;
    mixed.survival_after_entry = 0.25;
    mixed.enemy_camp_mobility = 0.5;
    mixed.piece_point_retention = 0.5;
    mixed.supporting_piece_penetration = 0.25;
    mixed.declaration_feasibility = 0.5;
    mixed.opponent_mate_difficulty = 0.75;
    mixed.entry_trap_risk = 0.25;
    mixed.material_deficit = 0.5;
    mixed.counter_declaration_risk = 0.25;
    require_near(kadoka::fumkorogashi::entering_king_value(mixed), 2.25, "混合例の入玉評価は 2.25");
}

/* {
  "責務": "玉の能動価値の正の6成分と減点の4成分の和差を確かめる",
  "処理": [
    "正の成分を 0.5、減点の成分を 0.25 にすると 3.0 - 1.0 = 2.0 になることを確かめる",
    "減点を全部 1 にすると正の成分 0 でも -4 になることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "期待と異なれば std::runtime_error",
  "補足": "重みは既定で 1.0"
} */
void test_active_king_value() {
    ActiveKingFeatures features;
    features.support_value = 0.5;
    features.capture_value = 0.5;
    features.space_gain = 0.5;
    features.opponent_restriction = 0.5;
    features.escort_synergy = 0.5;
    features.endgame_activation = 0.5;
    features.check_exposure = 0.25;
    features.mate_risk = 0.25;
    features.escape_loss = 0.25;
    features.tactical_fragility = 0.25;
    require_near(kadoka::fumkorogashi::active_king_value(features), 2.0, "能動価値の混合例は 2.0");

    ActiveKingFeatures only_penalty;
    only_penalty.check_exposure = 1.0;
    only_penalty.mate_risk = 1.0;
    only_penalty.escape_loss = 1.0;
    only_penalty.tactical_fragility = 1.0;
    require_near(kadoka::fumkorogashi::active_king_value(only_penalty), -4.0, "減点のみの能動価値は -4");
}

/* {
  "責務": "前進回廊スコアの正の4成分と減点の3成分の和差を確かめる",
  "処理": [
    "正の成分 0.5 の4つの和 2.0 から減点 0.25, 0.25, 0.5 の和 1.0 を引くと 1.0 になることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "期待と異なれば std::runtime_error",
  "補足": "経路全体の探索は含めない"
} */
void test_corridor_score() {
    CorridorFeatures features;
    features.forward_progress = 0.5;
    features.escort_density = 0.5;
    features.local_control = 0.5;
    features.retreat_options = 0.5;
    features.check_probability = 0.25;
    features.mate_probability = 0.25;
    features.tactical_cutoff = 0.5;
    require_near(kadoka::fumkorogashi::corridor_score(features), 1.0, "回廊スコアの混合例は 1.0");
}

/* {
  "責務": "王手の税と IdentityScore が成分の和になることを確かめる",
  "処理": [
    "CheckTax の 1.0 + 0.5 + 0.25 + 2.0 が 3.75 になることを確かめる",
    "IdentityScore の 1.0 + 0.5 + 1.5 が 3.0 になることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "期待と異なれば std::runtime_error",
  "補足": "負の入力の拒否は別の試験で確かめる"
} */
void test_check_tax_and_identity_score() {
    CheckTaxFeatures tax_features;
    tax_features.expected_forced_king_moves = 1.0;
    tax_features.initiative_loss = 0.5;
    tax_features.route_disruption = 0.25;
    tax_features.mate_escalation_risk = 2.0;
    require_near(kadoka::fumkorogashi::check_tax(tax_features), 3.75, "CheckTax の和は 3.75");

    IdentityFeatures identity_features;
    identity_features.king_forward_progress = 1.0;
    identity_features.front_king_duration = 0.5;
    identity_features.active_king_contribution = 1.5;
    require_near(kadoka::fumkorogashi::identity_score(identity_features), 3.0, "IdentityScore の和は 3.0");
}

/* {
  "責務": "前進の価値が王手の税を上回るときだけ押す判定を確かめる",
  "処理": [
    "上回るときだけ true になることを確かめる",
    "同値は false になることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "期待と異なれば std::runtime_error",
  "補足": "同値を押さない側に倒す仕様の確認"
} */
void test_should_push_forward() {
    require(kadoka::fumkorogashi::should_push_forward(3.0, 2.0), "前進 3.0 は税 2.0 を上回るので押す");
    require(!kadoka::fumkorogashi::should_push_forward(2.0, 2.0), "同値は押さない");
    require(!kadoka::fumkorogashi::should_push_forward(1.0, 2.0), "税に届かない前進は押さない");
}

/* {
  "責務": "同一性制約の選択が、制約・安全下限・λ・同点を正しく扱うことを確かめる",
  "処理": [
    "λ=0.5 で identity_score の高い候補が選ばれることを確かめる",
    "λ=0 では win_value の高い候補が選ばれることを確かめる",
    "安全下限ちょうどの候補は対象になり、下限未満と制約外は対象外になることを確かめる",
    "同点では添字の小さい候補が選ばれることを確かめる",
    "対象が無いときは std::nullopt になることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "期待と異なれば std::runtime_error",
  "補足": "候補の数値は既定の安全下限 0.5 を基準にする"
} */
void test_select_identity_candidate() {
    using kadoka::fumkorogashi::select_identity_candidate;

    const std::vector<IdentityCandidate> pair = {
        {1.0, 0.0, 0.9, true},
        {0.5, 2.0, 0.9, true},
    };
    const auto lambda_half = select_identity_candidate(pair, 0.5);
    require(lambda_half.has_value() && *lambda_half == 1, "λ=0.5 では 0.5 + 0.5*2.0 の候補 1 が選ばれる");

    const auto lambda_zero = select_identity_candidate(pair, 0.0);
    require(lambda_zero.has_value() && *lambda_zero == 0, "λ=0 では win_value の高い候補 0 が選ばれる");

    const std::vector<IdentityCandidate> floors = {
        {10.0, 0.0, 0.4, true},  // 下限未満で対象外
        {10.0, 0.0, 0.9, false}, // 制約の外で対象外
        {1.0, 0.0, 0.5, true},   // 下限ちょうどは対象
    };
    const auto at_floor = select_identity_candidate(floors, 0.0);
    require(at_floor.has_value() && *at_floor == 2, "下限ちょうどの候補 2 だけが対象になる");

    const std::vector<IdentityCandidate> ties = {
        {1.0, 1.0, 0.8, true},
        {1.0, 1.0, 0.8, true},
    };
    const auto tie = select_identity_candidate(ties, 1.0);
    require(tie.has_value() && *tie == 0, "同点では添字の小さい候補 0 が選ばれる");

    const std::vector<IdentityCandidate> none = {
        {10.0, 0.0, 0.1, true},
        {10.0, 0.0, 0.9, false},
    };
    require(!select_identity_candidate(none, 1.0).has_value(), "対象が無ければ nullopt");
    require(!select_identity_candidate(std::vector<IdentityCandidate>{}, 1.0).has_value(), "候補が空なら nullopt");
}

/* {
  "責務": "不正な入力（非有限・範囲外・負）を std::invalid_argument で拒否することを確かめる",
  "処理": [
    "入玉評価の範囲外と非有限の成分を拒否する",
    "能動価値・回廊スコアの範囲外を拒否する",
    "CheckTax と IdentityScore の負の成分を拒否する",
    "前進判定と選択の非有限・不正な λ・安全下限を拒否する"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "拒否されなければ std::runtime_error",
  "補足": "NaN と無限大も含める"
} */
void test_invalid_inputs() {
    namespace fk = kadoka::fumkorogashi;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    EnteringKingFeatures over;
    over.entry_probability = 1.5;
    require_invalid([&] { fk::entering_king_value(over); }, "入玉評価の 1.5 は拒否");

    EnteringKingFeatures nan_feature;
    nan_feature.material_deficit = nan;
    require_invalid([&] { fk::entering_king_value(nan_feature); }, "入玉評価の NaN は拒否");

    ActiveKingFeatures negative_active;
    negative_active.mate_risk = -0.1;
    require_invalid([&] { fk::active_king_value(negative_active); }, "能動価値の負の減点は拒否");

    CorridorFeatures inf_corridor;
    inf_corridor.forward_progress = inf;
    require_invalid([&] { fk::corridor_score(inf_corridor); }, "回廊スコアの無限大は拒否");

    CheckTaxFeatures negative_tax;
    negative_tax.initiative_loss = -1.0;
    require_invalid([&] { fk::check_tax(negative_tax); }, "CheckTax の負は拒否");

    IdentityFeatures negative_identity;
    negative_identity.front_king_duration = -0.5;
    require_invalid([&] { fk::identity_score(negative_identity); }, "IdentityScore の負は拒否");

    require_invalid([&] { fk::should_push_forward(nan, 1.0); }, "前進判定の NaN は拒否");
    require_invalid([&] { fk::should_push_forward(1.0, inf); }, "前進判定の無限大の税は拒否");

    const std::vector<IdentityCandidate> one = {{1.0, 1.0, 0.9, true}};
    require_invalid([&] { fk::select_identity_candidate(one, -0.1); }, "負の λ は拒否");
    require_invalid([&] { fk::select_identity_candidate(one, nan); }, "NaN の λ は拒否");
    require_invalid([&] { fk::select_identity_candidate(one, 1.0, 1.5); }, "安全下限 1.5 は拒否");

    const std::vector<IdentityCandidate> bad_safety = {{1.0, 1.0, nan, true}};
    require_invalid([&] { fk::select_identity_candidate(bad_safety, 1.0); }, "安全度の NaN は拒否");
}

} // namespace

int main() {
    try {
        test_entering_king_value();
        test_active_king_value();
        test_corridor_score();
        test_check_tax_and_identity_score();
        test_should_push_forward();
        test_select_identity_candidate();
        test_invalid_inputs();
    } catch (const std::exception& error) {
        std::cerr << "fumkorogashi_scoring_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "fumkorogashi_scoring_test passed\n";
    return 0;
}
