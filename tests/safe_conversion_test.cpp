#include "kadoka/safe_conversion/safe_conversion.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::safe_conversion::ConversionConfig;
using kadoka::safe_conversion::ConversionInput;
using kadoka::safe_conversion::ConversionState;
using kadoka::safe_conversion::ConversionStep;
using kadoka::safe_conversion::FallbackReason;
using kadoka::safe_conversion::MistakeEvidence;
using kadoka::safe_conversion::MistakeSignal;
using kadoka::safe_conversion::Mode;
using kadoka::safe_conversion::SafeConversionTelemetry;
using kadoka::safe_conversion::ScaledMistakeDetector;
using kadoka::safe_conversion::TransitionReason;

int failures = 0;

// 条件が偽なら失敗を数えて表示する
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

// 例外が投げられることを確認する
template <typename Fn> void expect_invalid(Fn fn, const std::string& message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    expect(false, message + "（invalid_argument が投げられなかった）");
}

// 強さと危険と勝ち筋を指定した入力を作る
ConversionInput make_input(double strength, double risk = 0.0, double win = 0.95, bool forced = false,
                           std::size_t advantage = 10) {
    ConversionInput input;
    input.mistake.strength = strength;
    input.catastrophic_risk = risk;
    input.win_lower_bound = win;
    input.forced_win = forced;
    input.advantage_plies = advantage;
    return input;
}

// 状態を1手進めて結果を返す（既定の閾値）
ConversionStep advance(const ConversionState& state, const ConversionInput& input) {
    return kadoka::safe_conversion::step(state, input, kadoka::safe_conversion::default_conversion_config());
}

// モードの機械名が規定どおりか
void test_mode_names() {
    expect(std::string(kadoka::safe_conversion::mode_name(Mode::Survive)) == "survive", "SURVIVE の機械名");
    expect(std::string(kadoka::safe_conversion::mode_name(Mode::Pressure)) == "pressure", "PRESSURE の機械名");
    expect(std::string(kadoka::safe_conversion::mode_name(Mode::Convert)) == "convert", "CONVERT の機械名");
}

// 検出器が regret を 1000 cp で正規化し、信頼度を掛け、強制負けで 1 にすること
void test_detector() {
    const ScaledMistakeDetector detector;
    MistakeEvidence evidence;
    evidence.regret_cp = 100.0;
    expect(detector.detect(evidence).strength == 0.1, "100 cp は強さ 0.1");

    evidence.regret_cp = 5000.0;
    expect(detector.detect(evidence).strength == 1.0, "大きな regret は 1 で頭打ち");

    evidence.regret_cp = 200.0;
    evidence.tactical_drop_cp = 800.0;
    expect(detector.detect(evidence).strength == 0.8, "悪化量の大きい方を使う");

    evidence = MistakeEvidence{};
    evidence.regret_cp = 1000.0;
    evidence.confidence = 0.5;
    expect(detector.detect(evidence).strength == 0.5, "信頼度を掛ける");

    evidence = MistakeEvidence{};
    evidence.forced_loss_entered = true;
    evidence.confidence = 0.0;
    const MistakeSignal forced = detector.detect(evidence);
    expect(forced.strength == 1.0 && forced.forced_loss, "強制負けの圏は信頼度に関わらず 1");

    MistakeEvidence bad;
    bad.regret_cp = -1.0;
    expect_invalid([&] { static_cast<void>(detector.detect(bad)); }, "負の regret は拒否する");
    bad = MistakeEvidence{};
    bad.confidence = 1.5;
    expect_invalid([&] { static_cast<void>(detector.detect(bad)); }, "信頼度の範囲外は拒否する");
}

// 着手の評価から根拠を作る純粋関数の定義と検査（#380 の候補 signal の定義）
void test_build_evidence() {
    using kadoka::safe_conversion::build_mistake_evidence;
    using kadoka::safe_conversion::MoveEvaluationInput;
    const ScaledMistakeDetector detector;

    MoveEvaluationInput input;
    input.best_cp = 500.0;
    input.played_cp = 300.0;
    MistakeEvidence evidence = build_mistake_evidence(input);
    expect(evidence.regret_cp == 200.0, "regret は最善手との差 200 cp");
    expect(evidence.tactical_drop_cp == 0.0, "駒得・玉の安全度に変化がなければ悪化量は 0");

    input.played_cp = 700.0;
    expect(build_mistake_evidence(input).regret_cp == 0.0, "最善手より良い手の regret は 0 に頭打ち");

    input = MoveEvaluationInput{};
    input.material_before_cp = 100.0;
    input.material_after_cp = 0.0;
    input.king_safety_before_cp = 0.0;
    input.king_safety_after_cp = -300.0;
    evidence = build_mistake_evidence(input);
    expect(evidence.tactical_drop_cp == 300.0, "悪化量は駒得と玉の安全度の減少分の大きい方（300）");

    input.material_after_cp = 150.0;
    expect(build_mistake_evidence(input).tactical_drop_cp == 300.0, "駒得の増加は悪化量に含めない");

    input = MoveEvaluationInput{};
    input.forced_loss_entered = true;
    input.confidence = 0.25;
    evidence = build_mistake_evidence(input);
    expect(evidence.forced_loss_entered && evidence.confidence == 0.25, "強制負けの圏と信頼度を引き継ぐ");
    expect(detector.detect(evidence).strength == 1.0, "強制負けの圏は検出で強さ 1");

    input = MoveEvaluationInput{};
    input.best_cp = 200.0;
    input.played_cp = 0.0;
    input.confidence = 0.5;
    expect(detector.detect(build_mistake_evidence(input)).strength == 0.1, "regret 200 cp・信頼度 0.5 は強さ 0.1");

    MoveEvaluationInput bad;
    bad.best_cp = std::nan("");
    expect_invalid([&] { static_cast<void>(build_mistake_evidence(bad)); }, "NaN の cp は拒否する");
    bad = MoveEvaluationInput{};
    bad.material_after_cp = INFINITY;
    expect_invalid([&] { static_cast<void>(build_mistake_evidence(bad)); }, "無限大の駒得は拒否する");
    bad = MoveEvaluationInput{};
    bad.confidence = -0.1;
    expect_invalid([&] { static_cast<void>(build_mistake_evidence(bad)); }, "信頼度の範囲外は拒否する");
}

// 閾値の帯の中の手は確認期間を保ち、閾値未満の手で解消されること（hysteresis）
void test_survive_hysteresis() {
    ConversionState state;
    // 閾値の帯（0.05 以上 0.1 未満）は連続数を増やさない一方、解消もしない
    state = advance(state, make_input(0.2)).next;
    state = advance(state, make_input(0.2)).next;
    state = advance(state, make_input(0.07)).next;
    expect(state.mistake_streak == 2, "帯の中の手は連続数を保つ");
    state = advance(state, make_input(0.2)).next;
    const ConversionStep confirmed = advance(state, make_input(0.2));
    expect(confirmed.next.mode == Mode::Pressure, "4手連続で PRESSURE へ移る");
    expect(confirmed.telemetry.reason == TransitionReason::MistakeConfirmed, "PRESSURE への理由は MistakeConfirmed");

    // 閾値未満の手で連続数が解消されること
    ConversionState reset;
    reset = advance(reset, make_input(0.2)).next;
    reset = advance(reset, make_input(0.2)).next;
    reset = advance(reset, make_input(0.0)).next;
    expect(reset.mistake_streak == 0, "閾値未満の手で連続数を解消する");
}

// 一時的な評価ノイズでは PRESSURE へ飛ばないこと
void test_noise_does_not_escalate() {
    ConversionState state;
    for (int i = 0; i < 40; ++i) {
        const double strength = (i % 2 == 0) ? 0.2 : 0.0;
        state = advance(state, make_input(strength)).next;
    }
    expect(state.mode == Mode::Survive, "交互のノイズでは SURVIVE のまま");
}

// PRESSURE から CONVERT へ、安全な勝ち筋が確認期間続いた時だけ移ること
void test_convert_confirmation() {
    ConversionState state;
    state.mode = Mode::Pressure;
    for (int i = 0; i < 3; ++i) {
        state = advance(state, make_input(0.2)).next;
    }
    expect(state.mode == Mode::Pressure, "3手では CONVERT へ移らない");
    const ConversionStep step_result = advance(state, make_input(0.2));
    expect(step_result.next.mode == Mode::Convert, "4手連続で CONVERT へ移る");
    expect(step_result.telemetry.reason == TransitionReason::ConversionConfirmed, "CONVERT への理由");

    // 有利の手数が足りない場合は安全な勝ち筋と見なさない
    ConversionState short_advantage;
    short_advantage.mode = Mode::Pressure;
    for (int i = 0; i < 10; ++i) {
        short_advantage = advance(short_advantage, make_input(0.2, 0.0, 0.95, false, 3)).next;
    }
    expect(short_advantage.mode == Mode::Pressure, "有利の手数が足りなければ CONVERT へ移らない");

    // 強制勝ちなら勝ち筋の信頼下限と有利の手数に依らない
    ConversionState forced;
    forced.mode = Mode::Pressure;
    for (int i = 0; i < 4; ++i) {
        forced = advance(forced, make_input(0.2, 0.0, 0.0, true, 0)).next;
    }
    expect(forced.mode == Mode::Convert, "強制勝ちは CONVERT の条件を満たす");
}

// PRESSURE は、ミスの解消が確認期間続いたら SURVIVE へ戻ること
void test_pressure_recovers_to_survive() {
    ConversionState state;
    state.mode = Mode::Pressure;
    ConversionStep last{};
    for (int i = 0; i < 4; ++i) {
        last = advance(state, make_input(0.0, 0.0, 0.0));
        state = last.next;
    }
    expect(state.mode == Mode::Survive, "ミスが解消されたら SURVIVE へ戻る");
    expect(last.telemetry.reason == TransitionReason::MistakeLost, "戻る理由は MistakeLost");
}

// 危険が上限を超えたら、CONVERT は PRESSURE へ、PRESSURE は SURVIVE へ1段階ずつ戻ること
void test_danger_rollback() {
    ConversionState convert;
    convert.mode = Mode::Convert;
    const ConversionStep first = advance(convert, make_input(0.0, 0.2));
    expect(first.next.mode == Mode::Pressure, "CONVERT で危険が上がると PRESSURE へ戻る");
    expect(first.telemetry.reason == TransitionReason::DangerRollback, "ロールバックの理由");
    expect(first.telemetry.fallback == FallbackReason::DangerRise, "危険の増加を fallback に記録する");

    const ConversionStep second = advance(first.next, make_input(0.0, 0.2));
    expect(second.next.mode == Mode::Survive, "危険が続けば SURVIVE へ戻る");

    ConversionState pressure;
    pressure.mode = Mode::Pressure;
    const ConversionStep from_pressure = advance(pressure, make_input(0.2, 0.2));
    expect(from_pressure.next.mode == Mode::Survive, "PRESSURE で危険が上がると SURVIVE へ戻る");
}

// CONVERT で勝ち筋の条件が崩れたら PRESSURE へ戻ること
void test_conversion_lost() {
    ConversionState convert;
    convert.mode = Mode::Convert;
    const ConversionStep lost = advance(convert, make_input(0.0, 0.0, 0.5));
    expect(lost.next.mode == Mode::Pressure, "勝ち筋の信頼下限が閾値未満なら PRESSURE へ戻る");
    expect(lost.telemetry.reason == TransitionReason::ConversionLost, "理由は ConversionLost");
    expect(lost.telemetry.fallback == FallbackReason::ConversionLost, "fallback は ConversionLost");
}

// SURVIVE から CONVERT へ直接は移らないこと
void test_no_direct_survive_to_convert() {
    ConversionState state;
    for (int i = 0; i < 20; ++i) {
        const ConversionStep result = advance(state, make_input(0.0, 0.0, 1.0, true, 100));
        expect(result.next.mode != Mode::Convert, "SURVIVE から CONVERT へ直接移らない");
        state = result.next;
    }
}

// 不正な閾値と入力は拒否すること
void test_validation() {
    const ConversionState state;
    ConversionConfig bad = kadoka::safe_conversion::default_conversion_config();
    bad.mistake_exit = 0.2;
    expect_invalid([&] { static_cast<void>(kadoka::safe_conversion::step(state, make_input(0.0), bad)); },
                   "exit が enter より大きい閾値は拒否する");
    bad = kadoka::safe_conversion::default_conversion_config();
    bad.pressure_confirm_plies = 0;
    expect_invalid([&] { static_cast<void>(kadoka::safe_conversion::step(state, make_input(0.0), bad)); },
                   "連続手数 0 は拒否する");
    expect_invalid([&] { static_cast<void>(advance(state, make_input(std::nan("")))); }, "NaN の強さは拒否する");
    expect_invalid([&] { static_cast<void>(advance(state, make_input(0.0, 1.5))); }, "範囲外の危険は拒否する");
}

// 同じ入力列から同じ判断記録の列になること（deterministic profile）
void test_determinism_and_telemetry() {
    std::vector<std::string> first;
    std::vector<std::string> second;
    for (int run = 0; run < 2; ++run) {
        ConversionState state;
        std::uint32_t seed = 12345U;
        for (int i = 0; i < 200; ++i) {
            seed = seed * 1103515245U + 12345U;
            const double strength = static_cast<double>((seed >> 16U) % 100U) / 100.0;
            const double risk = static_cast<double>((seed >> 8U) % 10U) / 100.0;
            const ConversionStep result = advance(state, make_input(strength, risk, 0.95, false, 5));
            (run == 0 ? first : second).push_back(kadoka::safe_conversion::telemetry_to_json_line(result.telemetry));
            state = result.next;
        }
    }
    expect(first == second, "同じ入力列から同じ判断記録になる");

    SafeConversionTelemetry record;
    record.ply = 7;
    record.mode_before = Mode::Pressure;
    record.mode_after = Mode::Convert;
    record.reason = TransitionReason::ConversionConfirmed;
    record.safety_margin = 0.05;
    record.detected_regret = 0.2;
    record.conversion_confidence = 0.95;
    const std::string line = kadoka::safe_conversion::telemetry_to_json_line(record);
    expect(line.find("\"schema\":\"safe_conversion_telemetry_v1\"") != std::string::npos, "schema を含む");
    expect(line.find("\"mode_after\":\"convert\"") != std::string::npos, "遷移後のモードを含む");
    expect(line.find("\"reason\":\"conversion_confirmed\"") != std::string::npos, "理由を含む");
    expect(line.find('\n') == std::string::npos, "1行で改行を含まない");
}

// 安全不変条件: 危険が上限を超えた手は CONVERT にならず、CONVERT は常に安全な勝ち筋の上にあること
void test_safety_invariant() {
    const ConversionConfig config = kadoka::safe_conversion::default_conversion_config();
    ConversionState state;
    std::uint32_t seed = 987654321U;
    for (int i = 0; i < 5000; ++i) {
        seed = seed * 1664525U + 1013904223U;
        const double strength = static_cast<double>((seed >> 12U) % 101U) / 100.0;
        const double risk = static_cast<double>((seed >> 4U) % 11U) / 100.0;
        // 勝ち筋の信頼下限は 0.8 から 1.0 の範囲にして、CONVERT への到達を試験列で確認できるようにする
        const double win = 0.8 + static_cast<double>((seed >> 20U) % 21U) / 100.0;
        const ConversionInput input =
            make_input(strength, risk, win, false, static_cast<std::size_t>((seed >> 24U) % 12U));
        const ConversionStep result = kadoka::safe_conversion::step(state, input, config);
        if (input.catastrophic_risk > config.danger_cap) {
            expect(result.next.mode != Mode::Convert, "危険が上限を超えた手で CONVERT にならない");
        }
        if (result.next.mode == Mode::Convert) {
            expect(kadoka::safe_conversion::is_safe_conversion(input, config), "CONVERT は安全な勝ち筋の上にある");
        }
        expect(!(state.mode == Mode::Survive && result.next.mode == Mode::Convert),
               "SURVIVE から直接 CONVERT にならない");
        state = result.next;
    }
    // 乱数列では CONVERT に到達しにくいため、到達する台本を別に流して試験の有効性を確認する
    ConversionState scripted;
    for (int i = 0; i < 4; ++i) {
        scripted = advance(scripted, make_input(0.2)).next;
    }
    for (int i = 0; i < 4; ++i) {
        scripted = advance(scripted, make_input(0.2, 0.0, 0.95, false, 10)).next;
    }
    expect(scripted.mode == Mode::Convert, "台本の列で CONVERT に到達する（試験の有効性）");
}

} // namespace

namespace {

// 複数評価器の一致の既定式と、高信頼の不一致の判定（#380）
void test_evaluator_agreement() {
    using kadoka::safe_conversion::AgreementConfig;
    using kadoka::safe_conversion::assess_evaluator_agreement;
    using kadoka::safe_conversion::EvaluatorVerdict;
    const auto verdict = [](double score_cp, double confidence) {
        EvaluatorVerdict value;
        value.score_cp = score_cp;
        value.confidence = confidence;
        return value;
    };

    // 開きが 10 cp の一致は、不一致と数えない
    auto agreed = assess_evaluator_agreement({verdict(100.0, 0.9), verdict(110.0, 0.8)});
    expect(agreed.spread_cp == 10.0, "開きは最大と最小の差");
    expect(!agreed.high_confidence_disagreement, "開きが閾値 100 cp 未満なら不一致と数えない");
    expect(std::fabs(agreed.confidence - 0.8 * (1.0 - 10.0 / 1000.0)) < 1e-9,
           "一致の信頼度は最低信頼度 × (1 - 開き/1000)");

    // 信頼できる評価器が 300 cp 開いて食い違えば高信頼の不一致
    auto disagreed = assess_evaluator_agreement({verdict(0.0, 0.9), verdict(300.0, 0.8)});
    expect(disagreed.high_confidence_disagreement, "全評価器が 0.6 以上で開きが 100 cp 以上なら高信頼の不一致");
    expect(std::fabs(disagreed.confidence - 0.8 * 0.7) < 1e-9, "不一致時の信頼度は最低信頼度 × 0.7");

    // 1 つでも信頼度が下限未満なら高信頼の不一致ではない
    expect(!assess_evaluator_agreement({verdict(0.0, 0.9), verdict(300.0, 0.5)}).high_confidence_disagreement,
           "信頼度が下限未満の評価器があれば高信頼の不一致ではない");

    // 同じ評価値は開き 0 とし、不一致と数えない（閾値 0 でも）
    AgreementConfig zero_threshold;
    zero_threshold.disagreement_spread_cp = 0.0;
    expect(!assess_evaluator_agreement({verdict(50.0, 1.0), verdict(50.0, 1.0)}, zero_threshold)
                .high_confidence_disagreement,
           "開き 0 は閾値 0 でも不一致と数えない");

    // 開きが 1000 cp 以上なら一致の信頼度は 0 に頭打ち
    expect(assess_evaluator_agreement({verdict(0.0, 1.0), verdict(5000.0, 1.0)}).confidence == 0.0,
           "開きの割合は 1 で頭打ちし、一致の信頼度は 0 になる");

    // 3 評価器では最大と最小の差を用いる
    expect(assess_evaluator_agreement({verdict(0.0, 1.0), verdict(200.0, 1.0), verdict(-150.0, 1.0)}).spread_cp ==
               350.0,
           "3 評価器の開きは最大と最小の差");

    // 不正な入力は拒否する
    expect_invalid([&] { static_cast<void>(assess_evaluator_agreement({verdict(0.0, 1.0)})); },
                   "評価器が 1 件なら拒否する");
    expect_invalid(
        [&] { static_cast<void>(assess_evaluator_agreement({verdict(std::nan(""), 1.0), verdict(0.0, 1.0)})); },
        "評価値が NaN なら拒否する");
    expect_invalid([&] { static_cast<void>(assess_evaluator_agreement({verdict(0.0, 1.5), verdict(0.0, 1.0)})); },
                   "評価器の信頼度が範囲外なら拒否する");
    AgreementConfig bad;
    bad.min_confidence = 1.5;
    expect_invalid([&] { static_cast<void>(assess_evaluator_agreement({verdict(0.0, 1.0), verdict(0.0, 1.0)}, bad)); },
                   "不一致の信頼度の下限が範囲外なら拒否する");
}

} // namespace

int main() {
    test_mode_names();
    test_detector();
    test_build_evidence();
    test_survive_hysteresis();
    test_noise_does_not_escalate();
    test_convert_confirmation();
    test_pressure_recovers_to_survive();
    test_danger_rollback();
    test_conversion_lost();
    test_no_direct_survive_to_convert();
    test_validation();
    test_determinism_and_telemetry();
    test_safety_invariant();
    test_evaluator_agreement();
    if (failures != 0) {
        std::cerr << failures << " 件の検査が失敗しました\n";
        return 1;
    }
    std::cout << "safe_conversion_test: all checks passed\n";
    return 0;
}
