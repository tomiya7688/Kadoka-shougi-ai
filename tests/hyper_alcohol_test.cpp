#include "kadoka/hyper_alcohol/hyper_alcohol.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::hyper_alcohol::advanced_knight_value;
using kadoka::hyper_alcohol::AdvancedKnightInputs;
using kadoka::hyper_alcohol::alcohol_concentration;
using kadoka::hyper_alcohol::alcohol_state_from_name;
using kadoka::hyper_alcohol::alcohol_state_name;
using kadoka::hyper_alcohol::AlcoholState;
using kadoka::hyper_alcohol::ConcentrationInputs;
using kadoka::hyper_alcohol::HyperAlcoholSettings;
using kadoka::hyper_alcohol::identity_mode_name;
using kadoka::hyper_alcohol::IdentityMode;
using kadoka::hyper_alcohol::keeps_soundness;
using kadoka::hyper_alcohol::oni_affinity;
using kadoka::hyper_alcohol::onigoroshi_value;
using kadoka::hyper_alcohol::OnigoroshiInputs;
using kadoka::hyper_alcohol::open_identity_viable;
using kadoka::hyper_alcohol::Provenance;
using kadoka::hyper_alcohol::provenance_name;
using kadoka::hyper_alcohol::pure_technique_name;
using kadoka::hyper_alcohol::PureTechnique;
using kadoka::hyper_alcohol::recovery_value;
using kadoka::hyper_alcohol::RecoveryInputs;
using kadoka::hyper_alcohol::surprise_dependency;
using kadoka::hyper_alcohol::trap_value;

/* {
  "責務": "[require: Releaseでも回帰条件を評価し、失敗理由を例外で報告する]",
  "処理": "[1: 条件が偽なら runtime_error を送出する]",
  "引数": "[condition: 期待する条件] [message: 失敗時の理由]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[条件が偽なら runtime_error]"
} */
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[near: 2つの値が許容誤差内で等しいかを判定する]",
  "処理": "[1: 差の絶対値が 1e-9 以下なら true]",
  "引数": "[a: 比較する値] [b: 比較する値]",
  "戻り値": "[ok: 許容誤差内なら true]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool near(double a, double b) {
    return std::fabs(a - b) <= 1e-9;
}

/* {
  "責務": "[expect_invalid: 関数が invalid_argument を送出することを確かめる]",
  "処理": "[1: 関数を呼ぶ] [2: invalid_argument なら成功、他の結果なら例外]",
  "引数": "[body: 呼び出す処理] [message: 失敗時の理由]",
  "戻り値": "[なし]",
  "副作用": "[body の副作用]",
  "エラー": "[invalid_argument が出ない場合は runtime_error]"
} */
template <typename Fn> void expect_invalid(Fn body, const std::string& message) {
    try {
        body();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "[test_advanced_knight: 高跳びの桂の価値が正の項の和から負の項の和を引いた値になり、範囲外を拒むことを検証する]",
  "処理": "[1: 既知の入力で値を比べる] [2: 範囲外・非有限の項で invalid_argument を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致は runtime_error]"
} */
void test_advanced_knight() {
    AdvancedKnightInputs inputs;
    inputs.fork_pressure = 0.5;
    inputs.square_control = 0.25;
    inputs.tempo_gain = 0.25;
    inputs.attack_synergy = 0.0;
    inputs.capture_risk = 0.5;
    inputs.retreat_impossibility = 0.25;
    inputs.stranded_probability = 0.0;
    require(near(advanced_knight_value(inputs), 0.25), "advanced_knight_value: expected 0.25");

    AdvancedKnightInputs zero;
    require(near(advanced_knight_value(zero), 0.0), "advanced_knight_value: zero input must give 0");

    AdvancedKnightInputs bad = zero;
    bad.capture_risk = 1.5;
    expect_invalid([&] { return advanced_knight_value(bad); }, "advanced_knight_value: out of range must throw");
    bad = zero;
    bad.tempo_gain = std::numeric_limits<double>::quiet_NaN();
    expect_invalid([&] { return advanced_knight_value(bad); }, "advanced_knight_value: NaN must throw");
}

/* {
  "責務": "[test_concentration: 急襲の濃度が5項の和になり、範囲外を拒むことを検証する]",
  "処理": "[1: 全項 0.2 の和が 1.0 になることを比べる] [2: 負の項で invalid_argument を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致は runtime_error]"
} */
void test_concentration() {
    ConcentrationInputs inputs;
    inputs.tactical_commitment = 0.2;
    inputs.irreversible_attack_moves = 0.2;
    inputs.sacrifice_amount = 0.2;
    inputs.king_exposure = 0.2;
    inputs.knight_overextension = 0.2;
    require(near(alcohol_concentration(inputs), 1.0), "alcohol_concentration: expected 1.0");

    ConcentrationInputs bad;
    bad.king_exposure = -0.1;
    expect_invalid([&] { return alcohol_concentration(bad); }, "alcohol_concentration: negative must throw");
}

/* {
  "責務": "[test_trap_value: 罠の価値が誤りの確率と罰の価値の積になり、範囲外を拒むことを検証する]",
  "処理": "[1: 0.5 と 0.5 の積が 0.25 になることを比べる] [2: 範囲外で invalid_argument を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致は runtime_error]"
} */
void test_trap_value() {
    require(near(trap_value(0.5, 0.5), 0.25), "trap_value: expected 0.25");
    require(near(trap_value(0.0, 1.0), 0.0), "trap_value: zero probability must give 0");
    expect_invalid([] { return trap_value(1.5, 0.5); }, "trap_value: probability above 1 must throw");
}

/* {
  "責務": "[test_onigoroshi_soundness: 鬼殺しの価値が最善応手を含み、罠の上振れだけでは下限を満たさないことを検証する]",
  "処理": "[1: 既知の入力で値を比べる] [2: 最善応手が 0 の入力は下限を満たさないことを確かめる] [3: 下限が範囲外なら invalid_argument]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致は runtime_error]"
} */
void test_onigoroshi_soundness() {
    OnigoroshiInputs inputs;
    inputs.best_response_value = 0.5;
    inputs.exploit_upside = 0.25;
    inputs.transition_value = 0.25;
    inputs.refutation_risk = 0.125;
    require(near(onigoroshi_value(inputs), 0.875), "onigoroshi_value: expected 0.875");

    const HyperAlcoholSettings settings;
    require(keeps_soundness(inputs, settings.soundness_floor), "keeps_soundness: sound branch must pass");

    OnigoroshiInputs trap_only;
    trap_only.best_response_value = 0.0;
    trap_only.exploit_upside = 1.0;
    require(!keeps_soundness(trap_only, settings.soundness_floor),
            "keeps_soundness: exploit-only branch must not pass");

    expect_invalid([&] { return keeps_soundness(inputs, 1.5); }, "keeps_soundness: floor above 1 must throw");
    OnigoroshiInputs bad = inputs;
    bad.refutation_risk = -0.5;
    expect_invalid([&] { return onigoroshi_value(bad); }, "onigoroshi_value: negative risk must throw");
}

/* {
  "責務": "[test_recovery: 回収価値が正の4項の和から恒久的な損失を引いた値になることを検証する]",
  "処理": "[1: 既知の入力で値を比べる] [2: 範囲外で invalid_argument を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致は runtime_error]"
} */
void test_recovery() {
    RecoveryInputs inputs;
    inputs.survival = 0.5;
    inputs.transition_quality = 0.25;
    inputs.compensation = 0.25;
    inputs.future_attack = 0.0;
    inputs.permanent_structure_loss = 0.5;
    require(near(recovery_value(inputs), 0.5), "recovery_value: expected 0.5");

    RecoveryInputs bad;
    bad.future_attack = 2.0;
    expect_invalid([&] { return recovery_value(bad); }, "recovery_value: out of range must throw");
}

/* {
  "責務": "[test_surprise_and_identity: 奇襲依存度の符号と OPEN_IDENTITY の判定を検証する]",
  "処理": "[1: 非公開が高い時に正の依存度になることを比べる] [2: 下限との比較を確かめる] [3: 範囲外で invalid_argument を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致は runtime_error]"
} */
void test_surprise_and_identity() {
    require(near(surprise_dependency(0.75, 0.5), 0.25), "surprise_dependency: expected 0.25");
    require(surprise_dependency(0.25, 0.75) < 0.0, "surprise_dependency: reversed must be negative");

    const HyperAlcoholSettings settings;
    require(open_identity_viable(0.5, settings.open_identity_floor), "open_identity_viable: at floor must pass");
    require(!open_identity_viable(0.4, settings.open_identity_floor), "open_identity_viable: below floor must fail");
    expect_invalid([] { return open_identity_viable(-0.1, 0.5); }, "open_identity_viable: negative rate must throw");
    expect_invalid([] { return surprise_dependency(0.5, 1.2); }, "surprise_dependency: rate above 1 must throw");
}

/* {
  "責務": "[test_oni_affinity: territory の親和度が特徴と重みの内積になり、不正な入力を拒むことを検証する]",
  "処理": "[1: 既知の内積を比べる] [2: 個数の不一致・空・負の重みで invalid_argument を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致は runtime_error]"
} */
void test_oni_affinity() {
    const std::vector<double> features = {1.0, 0.5, 0.0};
    const std::vector<double> weights = {0.5, 1.0, 3.0};
    require(near(oni_affinity(features, weights), 1.0), "oni_affinity: expected 1.0");

    const std::vector<double> short_weights = {0.5};
    expect_invalid([&] { return oni_affinity(features, short_weights); }, "oni_affinity: size mismatch must throw");
    const std::vector<double> empty;
    expect_invalid([&] { return oni_affinity(empty, empty); }, "oni_affinity: empty must throw");
    const std::vector<double> negative = {-1.0, 1.0, 1.0};
    expect_invalid([&] { return oni_affinity(features, negative); }, "oni_affinity: negative weight must throw");
}

/* {
  "責務": "[test_names: 状態・identity・由来・参照実装の表示名が一意で、状態は名前から引けることを検証する]",
  "処理": "[1: 11件の状態を名前から引き直して一致を比べる] [2: 名前が無い時は nullopt を確かめる] [3: 他の表示名が期待どおりかを比べる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致は runtime_error]"
} */
void test_names() {
    const std::vector<AlcoholState> states = {
        AlcoholState::SoberSetup,    AlcoholState::FirstShot,  AlcoholState::High,     AlcoholState::Hyper,
        AlcoholState::TrapTriggered, AlcoholState::Resisted,   AlcoholState::Hangover, AlcoholState::SwitchDrink,
        AlcoholState::SecondRound,   AlcoholState::Descendant, AlcoholState::Outside,
    };
    for (std::size_t i = 0; i < states.size(); ++i) {
        const std::string name(alcohol_state_name(states[i]));
        const std::optional<AlcoholState> back = alcohol_state_from_name(name);
        require(back.has_value() && *back == states[i], "alcohol_state: name round trip failed");
        for (std::size_t j = 0; j < i; ++j)
            require(alcohol_state_name(states[j]) != name, "alcohol_state: names must be unique");
    }
    require(!alcohol_state_from_name("UNKNOWN").has_value(), "alcohol_state: unknown name must be nullopt");
    require(alcohol_state_name(AlcoholState::SoberSetup) == "SOBER_SETUP", "alcohol_state: SOBER_SETUP name");
    require(identity_mode_name(IdentityMode::Hidden) == "HIDDEN_IDENTITY", "identity: HIDDEN_IDENTITY name");
    require(provenance_name(Provenance::AiRepairedBranch) == "AI_REPAIRED_BRANCH", "provenance: name");
    require(pure_technique_name(PureTechnique::AdvancedKnightAttack) == "pure_advanced_knight_attack_v1",
            "pure_technique: advanced knight machine name");
    require(pure_technique_name(PureTechnique::TrapSoundnessTradeoff) == "pure_trap_soundness_tradeoff_v1",
            "pure_technique: trap soundness machine name");
}

} // namespace

/* {
  "責務": "[main: 純粋部分の試験を順に実行し、失敗時は終了コード1を返す]",
  "処理": "[1: 各試験を呼ぶ] [2: 例外があれば理由を標準エラーへ出して1を返す]",
  "引数": "[なし]",
  "戻り値": "[exit_code: 全て成功なら0]",
  "副作用": "[標準エラーへ失敗理由を書く]",
  "エラー": "[試験の失敗は1]"
} */
int main() {
    try {
        test_advanced_knight();
        test_concentration();
        test_trap_value();
        test_onigoroshi_soundness();
        test_recovery();
        test_surprise_and_identity();
        test_oni_affinity();
        test_names();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "hyper_alcohol_test: ok\n";
    return 0;
}
