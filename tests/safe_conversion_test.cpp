#include "kadoka/safe_conversion/safe_conversion.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::safe_conversion::FallbackReason;
using kadoka::safe_conversion::MistakeSignal;
using kadoka::safe_conversion::Mode;
using kadoka::safe_conversion::Observation;
using kadoka::safe_conversion::OpponentMistakeDetector;
using kadoka::safe_conversion::RegretThresholdDetector;
using kadoka::safe_conversion::SafeConversionController;
using kadoka::safe_conversion::SafeConversionProfile;
using kadoka::safe_conversion::StepRecord;
using kadoka::safe_conversion::TransitionReason;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_throws: 例外が送出されることを確かめる],
//   処理: [1: 関数を実行する] [2: std::invalid_argument が出なければ失敗とする],
//   引数: [action: 実行する処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [例外が出なければruntime_error]
// }
template <typename Action> void expect_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [ready_observation: 勝ち筋が確立している入力を作る],
//   処理: [1: 評価・信頼度・危険度を勝ち筋の条件を満たす値にする],
//   戻り値: [observation: 入力],
//   副作用: [なし],
//   エラー: [なし]
// }
Observation ready_observation() {
    Observation observation;
    observation.advantage_cp = 600;
    observation.danger = 0.0;
    observation.conversion_confidence = 0.9;
    return observation;
}

// {
//   責務: [mistake_observation: 相手のミスが明確な入力を作る],
//   処理: [1: regret を閾値を超える値にし、評価は保持下限を超える値にする],
//   戻り値: [observation: 入力],
//   副作用: [なし],
//   エラー: [なし]
// }
Observation mistake_observation() {
    Observation observation;
    observation.advantage_cp = 300;
    observation.opponent_regret_cp = 300;
    observation.detector_confidence = 1.0;
    return observation;
}

// {
//   責務: [calm_observation: 相手のミスも勝ち筋も無い入力を作る],
//   処理: [1: すべての値を既定（危険なし・ミスなし）にする],
//   戻り値: [observation: 入力],
//   副作用: [なし],
//   エラー: [なし]
// }
Observation calm_observation() {
    return Observation{};
}

// {
//   責務: [make_controller: 参照プロファイルと regret 閾値100の検出器で状態機械を作る],
//   処理: [1: 参照プロファイルを取る] [2: 閾値100の検出器を共有して作る],
//   戻り値: [controller: 状態機械],
//   副作用: [なし],
//   エラー: [なし]
// }
SafeConversionController make_controller() {
    return SafeConversionController(kadoka::safe_conversion::reference_profile(),
                                    std::make_shared<RegretThresholdDetector>(100));
}

// {
//   責務: [promote_to_pressure: SURVIVE から確認回数を経て PRESSURE へ進める],
//   処理: [1: 相手のミスの入力を確認回数だけ与える] [2: 最後の手の記録を返す],
//   引数: [controller: 状態機械] [plies: 与える手数],
//   戻り値: [record: 最後の手の記録],
//   副作用: [状態機械の状態を変える],
//   エラー: [なし]
// }
StepRecord promote_to_pressure(SafeConversionController& controller, const int plies) {
    StepRecord record;
    for (int i = 0; i < plies; ++i)
        record = controller.step(mistake_observation());
    return record;
}

// {
//   責務: [test_profile_validation: プロファイルの値域と大小関係の違反を拒否する],
//   処理: [1: 参照プロファイルは受理する] [2: 違反した値を1つずつ拒否する],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_profile_validation() {
    const SafeConversionProfile reference = kadoka::safe_conversion::reference_profile();
    kadoka::safe_conversion::validate_profile(reference);

    auto broken = [&](auto mutate) {
        SafeConversionProfile profile = reference;
        mutate(profile);
        return profile;
    };
    expect_throws([&] { kadoka::safe_conversion::validate_profile(broken([](auto& p) { p.name.clear(); })); },
                  "空の名前を受理した");
    expect_throws([&] { kadoka::safe_conversion::validate_profile(broken([](auto& p) { p.confirm_plies = 0; })); },
                  "確認回数0を受理した");
    expect_throws([&] { kadoka::safe_conversion::validate_profile(broken([](auto& p) { p.release_plies = 0; })); },
                  "解除回数0を受理した");
    expect_throws(
        [&] {
            kadoka::safe_conversion::validate_profile(
                broken([](auto& p) { p.convert_danger_max = p.danger_cap + 0.1; }));
        },
        "convert_danger_max が danger_cap を超えても受理した");
    expect_throws(
        [&] {
            kadoka::safe_conversion::validate_profile(
                broken([](auto& p) { p.keep_advantage_cp = p.convert_advantage_cp + 1; }));
        },
        "keep_advantage_cp が convert_advantage_cp を超えても受理した");
    expect_throws([&] { kadoka::safe_conversion::validate_profile(broken([](auto& p) { p.danger_cap = 1.5; })); },
                  "danger_cap の範囲外を受理した");
    expect_throws(
        [&] { kadoka::safe_conversion::validate_profile(broken([](auto& p) { p.detector_min_confidence = -0.1; })); },
        "信頼度の下限の範囲外を受理した");
}

// {
//   責務: [test_observation_validation: 入力の値域違反を拒否し、状態を変えないことを確かめる],
//   処理: [1: 範囲外の入力を拒否する] [2: 拒否後も状態が SURVIVE のままであることを確かめる],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_observation_validation() {
    auto controller = make_controller();
    Observation nan_danger = calm_observation();
    nan_danger.danger = std::nan("");
    expect_throws([&] { controller.step(nan_danger); }, "NaN の危険度を受理した");

    Observation over_danger = calm_observation();
    over_danger.danger = 1.01;
    expect_throws([&] { controller.step(over_danger); }, "範囲外の危険度を受理した");

    Observation negative_regret = calm_observation();
    negative_regret.opponent_regret_cp = -1;
    expect_throws([&] { controller.step(negative_regret); }, "負の regret を受理した");

    Observation bad_confidence = calm_observation();
    bad_confidence.conversion_confidence = 2.0;
    expect_throws([&] { controller.step(bad_confidence); }, "範囲外の勝ち筋の信頼度を受理した");

    require(controller.mode() == Mode::survive, "拒否した入力で状態が変わった");
}

// {
//   責務: [test_detector_interface: 参照検出器の閾値・強制負け・不正な閾値を検証する],
//   処理: [1: regret の閾値未満は検出しない] [2: 閾値以上と強制負けは検出する] [3: 閾値1未満は拒否する],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_detector_interface() {
    const RegretThresholdDetector detector(150);
    require(detector.name() == "regret_threshold_v1", "検出器の名前が違う");

    Observation below;
    below.opponent_regret_cp = 149;
    below.detector_confidence = 0.8;
    require(!detector.detect(below).detected, "閾値未満で検出した");

    Observation at_threshold;
    at_threshold.opponent_regret_cp = 150;
    at_threshold.detector_confidence = 0.8;
    const MistakeSignal signal = detector.detect(at_threshold);
    require(signal.detected, "閾値ちょうどで検出しなかった");
    require(signal.confidence == 0.8, "信頼度を添えて返さなかった");

    Observation forced_loss;
    forced_loss.opponent_forced_loss = true;
    require(detector.detect(forced_loss).detected, "強制負けの域で検出しなかった");

    expect_throws([] { RegretThresholdDetector invalid(0); }, "閾値0を受理した");
}

// {
//   責務: [test_hysteresis_promotion: 相手のミスを連続手数で確認してから PRESSURE へ進むことを検証する],
//   処理: [1: 1手だけの検出では進まない] [2: 途切れると連続手数が0に戻る] [3: 確認回数の連続で進む],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_hysteresis_promotion() {
    auto controller = make_controller();
    const auto first = controller.step(mistake_observation());
    require(first.mode_after == Mode::survive, "1手の検出で PRESSURE へ進んだ");
    require(first.fallback == FallbackReason::mistake_unconfirmed, "未確認の理由が記録されない");
    require(first.mistake_streak == 1, "連続手数が1にならない");

    // 途切れると連続手数は0に戻る
    controller.step(calm_observation());
    require(controller.step(mistake_observation()).mistake_streak == 1, "途切れた後に連続手数が戻らない");

    const auto third = promote_to_pressure(controller, 2);
    require(third.mode_after == Mode::pressure, "確認回数の連続で PRESSURE へ進まなかった");
    require(third.reason == TransitionReason::mistake_confirmed, "遷移理由が違う");
    require(!third.attack_permitted, "PRESSURE で攻撃を許した");
}

// {
//   責務: [test_detection_requires_confidence_and_advantage: 信頼度不足と評価の不足では検出を数えないことを検証する],
//   処理: [1: 信頼度が下限未満の検出は数えない] [2: 評価が保持下限未満の検出は数えない],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_detection_requires_confidence_and_advantage() {
    auto controller = make_controller();
    Observation weak = mistake_observation();
    weak.detector_confidence = 0.3;
    for (int i = 0; i < 5; ++i)
        controller.step(weak);
    require(controller.mode() == Mode::survive, "信頼度不足の検出で昇格した");

    Observation lost_advantage = mistake_observation();
    lost_advantage.advantage_cp = 100;
    for (int i = 0; i < 5; ++i)
        controller.step(lost_advantage);
    require(controller.mode() == Mode::survive, "評価が保持下限未満の検出で昇格した");
}

// {
//   責務: [test_conversion_hysteresis: 勝ち筋の条件を連続手数で確認してから CONVERT へ進むことを検証する],
//   処理: [1: 1手の条件成立では進まない] [2: 途切れた後は数え直す] [3: 確認回数の連続で進む],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_conversion_hysteresis() {
    auto controller = make_controller();
    promote_to_pressure(controller, 3);
    require(controller.mode() == Mode::pressure, "準備に失敗した");

    controller.step(ready_observation());
    controller.step(calm_observation());
    const auto after_break = controller.step(ready_observation());
    require(after_break.mode_after == Mode::pressure, "途切れた条件で CONVERT へ進んだ");
    require(after_break.conversion_streak == 1, "途切れた後に数え直していない");

    controller.step(ready_observation());
    const auto confirmed = controller.step(ready_observation());
    require(confirmed.mode_after == Mode::convert, "確認回数の連続で CONVERT へ進まなかった");
    require(confirmed.reason == TransitionReason::conversion_confirmed, "遷移理由が違う");
    require(confirmed.attack_permitted, "CONVERT で攻撃を許さなかった");
}

// {
//   責務: [test_convert_keep_band: CONVERT を保つ下限と入る下限の間では戻らないことを検証する],
//   処理: [1: 入る下限より低く保持下限より高い評価では CONVERT を保つ] [2: 保持下限を下回ると PRESSURE へ戻す],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_convert_keep_band() {
    auto controller = make_controller();
    promote_to_pressure(controller, 3);
    for (int i = 0; i < 3; ++i)
        controller.step(ready_observation());
    require(controller.mode() == Mode::convert, "準備に失敗した");

    Observation middle = calm_observation();
    middle.advantage_cp = 300;
    const auto held = controller.step(middle);
    require(held.mode_after == Mode::convert, "保持の帯で CONVERT が戻った");
    require(held.fallback == FallbackReason::none, "保持の帯で理由が付いた");

    Observation low = calm_observation();
    low.advantage_cp = 100;
    const auto lost = controller.step(low);
    require(lost.mode_after == Mode::pressure, "保持下限を下回っても戻らなかった");
    require(lost.reason == TransitionReason::advantage_lost, "遷移理由が違う");
    require(lost.fallback == FallbackReason::advantage_below_keep, "フォールバック理由が違う");
}

// {
//   責務: [test_danger_rollback: 危険の上昇で攻撃を止めて即時に戻ることを検証する],
//   処理: [1: CONVERT の上限を超えたら PRESSURE へ即時に戻す] [2: 絶対上限を超えたら SURVIVE へ即時に戻す] [3: 安全域へ戻っても確認を待つ],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_danger_rollback() {
    auto controller = make_controller();
    promote_to_pressure(controller, 3);
    for (int i = 0; i < 3; ++i)
        controller.step(ready_observation());
    require(controller.mode() == Mode::convert, "準備に失敗した");

    Observation soft = ready_observation();
    soft.danger = 0.1; // CONVERT の上限 0.05 を超え、絶対上限 0.2 以下
    const auto soft_record = controller.step(soft);
    require(soft_record.mode_after == Mode::pressure, "CONVERT の上限超過で PRESSURE へ戻らなかった");
    require(soft_record.reason == TransitionReason::danger_soft_rollback, "遷移理由が違う");
    require(!soft_record.attack_permitted, "上限超過の手で攻撃を許した");

    // 安全域へ戻っても、すぐに CONVERT へ戻らない
    const auto recovered_once = controller.step(ready_observation());
    require(recovered_once.mode_after == Mode::pressure, "安全域へ戻った1手で CONVERT へ進んだ");

    Observation hard = ready_observation();
    hard.danger = 0.5; // 絶対上限超過
    const auto hard_record = controller.step(hard);
    require(hard_record.mode_after == Mode::survive, "絶対上限超過で SURVIVE へ戻らなかった");
    require(hard_record.reason == TransitionReason::danger_hard_rollback, "遷移理由が違う");
    require(hard_record.fallback == FallbackReason::danger_over_cap, "フォールバック理由が違う");
}

// {
//   責務: [test_false_positive_recovery: 誤検出が解除回数だけ続いたら SURVIVE へ戻ることを検証する],
//   処理: [1: PRESSURE にしてから検出を止める] [2: 解除回数の手で SURVIVE へ戻ることを確かめる],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_false_positive_recovery() {
    auto controller = make_controller();
    promote_to_pressure(controller, 3);
    StepRecord last;
    for (int i = 0; i < 3; ++i)
        last = controller.step(calm_observation());
    require(controller.mode() == Mode::pressure, "解除回数に届く前に戻った");
    last = controller.step(calm_observation());
    require(last.mode_after == Mode::survive, "解除回数で SURVIVE へ戻らなかった");
    require(last.reason == TransitionReason::mistake_cleared, "遷移理由が違う");
}

// {
//   責務: [test_safety_invariant_random: 決定的な乱数列で、全状態の安全不変条件と遷移の規則を検証する],
//   処理: [1: 固定の線形合同法で入力列を作る] [2: 手ごとに不変条件と遷移規則を確かめる] [3: 各状態と各ロールバックが現れたことを確かめる],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [違反はruntime_error]
// }
void test_safety_invariant_random() {
    const SafeConversionProfile profile = kadoka::safe_conversion::reference_profile();
    SafeConversionController controller(profile, std::make_shared<RegretThresholdDetector>(100));

    // 固定の線形合同法。同じ値を毎回返すため、テストは再現できる
    std::uint64_t state = 20260423U;
    auto next_unit = [&state]() {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<double>(state >> 11) / static_cast<double>(1ULL << 53);
    };

    std::size_t convert_plies = 0;
    std::size_t pressure_plies = 0;
    std::size_t soft_rollbacks = 0;
    std::size_t hard_rollbacks = 0;
    std::size_t cleared = 0;
    std::size_t advantage_losses = 0;
    Mode previous = controller.mode();
    for (int step_index = 0; step_index < 20000; ++step_index) {
        // 50手ごとに局面の傾向を変え、各状態へ入る経路を通す
        const int phase = (step_index / 50) % 4;
        Observation observation;
        observation.advantage_cp = static_cast<int>(next_unit() * 1500.0) - 600;
        observation.opponent_regret_cp = static_cast<int>(next_unit() * 400.0);
        observation.opponent_forced_loss = next_unit() < 0.02;
        observation.detector_confidence = next_unit();
        observation.danger = next_unit() * 0.4;
        observation.forced_win = next_unit() < 0.01;
        observation.conversion_confidence = next_unit();
        if (phase == 1) {
            // 勝ち筋が見える局面: 評価が高く、危険は小さい
            observation.advantage_cp = 600 + static_cast<int>(next_unit() * 300.0);
            observation.danger = next_unit() * 0.04;
            observation.conversion_confidence = 0.9;
        } else if (phase == 2) {
            // 相手のミスが続く局面
            observation.opponent_regret_cp = 200 + static_cast<int>(next_unit() * 200.0);
            observation.detector_confidence = 0.9;
            observation.advantage_cp = 500 + static_cast<int>(next_unit() * 300.0);
            observation.conversion_confidence = 0.9;
            // 10手に1回だけ、CONVERT の上限を超え絶対上限は超えない危険を入れる（局面の末尾は避ける）
            observation.danger = (step_index % 10 == 4) ? 0.1 : next_unit() * 0.04;
        } else if (phase == 3) {
            // 相手のミスが無く評価が落ちる局面。危険は小さく、評価の低下と誤検出からの復帰を通す
            observation.opponent_regret_cp = 0;
            observation.opponent_forced_loss = false;
            observation.danger = next_unit() * 0.01;
            observation.advantage_cp = static_cast<int>(next_unit() * 750.0) - 600;
        }

        const StepRecord record = controller.step(observation);

        // 安全不変条件: 攻撃は CONVERT の時だけで、危険は上限内、絶対上限超過では必ず SURVIVE
        require(record.attack_permitted == (record.mode_after == Mode::convert), "攻撃の許可が状態と一致しない");
        if (record.attack_permitted)
            require(observation.danger <= profile.convert_danger_max, "上限を超えた危険で攻撃を許した");
        if (observation.danger > profile.danger_cap)
            require(record.mode_after == Mode::survive, "絶対上限超過で SURVIVE へ戻らなかった");

        // 遷移の規則: SURVIVE→PRESSURE、PRESSURE→SURVIVE/CONVERT、CONVERT→PRESSURE（絶対上限超過時のみ SURVIVE）
        switch (previous) {
        case Mode::survive:
            require(record.mode_after != Mode::convert, "SURVIVE から直接 CONVERT へ進んだ");
            break;
        case Mode::pressure:
            break;
        case Mode::convert:
            if (record.mode_after == Mode::survive)
                require(observation.danger > profile.danger_cap, "CONVERT から安全域のまま SURVIVE へ戻った");
            break;
        }
        // 遷移理由は状態が変わった時だけ付く
        if (record.reason != TransitionReason::none)
            require(record.mode_before != record.mode_after, "状態が変わらないのに遷移理由が付いた");

        switch (record.mode_after) {
        case Mode::survive:
            break;
        case Mode::pressure:
            ++pressure_plies;
            break;
        case Mode::convert:
            ++convert_plies;
            break;
        }
        if (record.reason == TransitionReason::danger_soft_rollback)
            ++soft_rollbacks;
        if (record.reason == TransitionReason::danger_hard_rollback)
            ++hard_rollbacks;
        if (record.reason == TransitionReason::mistake_cleared)
            ++cleared;
        if (record.reason == TransitionReason::advantage_lost)
            ++advantage_losses;
        previous = record.mode_after;
    }

    // 試験が各経路を通ったことを確かめる
    require(convert_plies > 0, "CONVERT の経路を通らなかった");
    require(pressure_plies > 0, "PRESSURE の経路を通らなかった");
    require(soft_rollbacks > 0, "CONVERT から PRESSURE への戻りを通らなかった");
    require(hard_rollbacks > 0, "絶対上限による戻りを通らなかった");
    require(cleared > 0, "誤検出からの復帰を通らなかった");
    require(advantage_losses > 0, "評価の低下による戻りを通らなかった");
}

// {
//   責務: [test_deterministic_replay: 同じ入力列は同じ記録列になり、reset後も同じになることを検証する],
//   処理: [1: 入力列を2回の新しい状態機械に与えて記録を比べる] [2: reset後に同じ入力列を与えて記録を比べる],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_deterministic_replay() {
    const std::vector<Observation> sequence = {
        mistake_observation(), mistake_observation(), mistake_observation(), ready_observation(), ready_observation(),
        ready_observation(),   ready_observation(),   calm_observation(),    calm_observation(),
    };

    auto run = [&](SafeConversionController& controller) {
        std::vector<std::string> lines;
        for (const Observation& observation : sequence)
            lines.push_back(kadoka::safe_conversion::to_json(controller.step(observation)));
        return lines;
    };

    auto first = make_controller();
    auto second = make_controller();
    const auto first_lines = run(first);
    require(first_lines == run(second), "同じ入力列で記録が一致しない");

    first.reset();
    require(first.mode() == Mode::survive, "reset で SURVIVE に戻らなかった");
    require(first_lines == run(first), "reset 後の記録が一致しない");
}

// {
//   責務: [test_telemetry_json: 記録の JSON の形式と安全余裕を検証する],
//   処理: [1: 1手目の記録を JSON にする] [2: キー順と安全余裕の値を確かめる],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_telemetry_json() {
    auto controller = make_controller();
    Observation observation = calm_observation();
    observation.danger = 0.05;
    const StepRecord record = controller.step(observation);
    require(record.safety_margin > 0.149 && record.safety_margin < 0.151, "安全余裕が danger_cap - danger でない");

    const std::string json = kadoka::safe_conversion::to_json(record);
    const std::string expected_prefix = "{\"mode_before\":\"survive\",\"mode_after\":\"survive\",\"reason\":\"none\","
                                        "\"fallback\":\"mistake_unconfirmed\",\"safety_margin\":0.150000,";
    require(json.rfind(expected_prefix, 0) == 0, "JSON の先頭が想定と違う: " + json);
    require(json.find("\"attack_permitted\":false}") != std::string::npos, "攻撃の許可の項目が無い");
}

// {
//   責務: [test_invalid_construction: 不正なプロファイルと空の検出器を拒否することを検証する],
//   処理: [1: 空の検出器を拒否する] [2: 不正な閾値のプロファイルを拒否する],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_invalid_construction() {
    expect_throws([] { SafeConversionController controller(kadoka::safe_conversion::reference_profile(), nullptr); },
                  "空の検出器を受理した");

    SafeConversionProfile profile = kadoka::safe_conversion::reference_profile();
    profile.confirm_plies = 0;
    expect_throws([&] { SafeConversionController controller(profile, std::make_shared<RegretThresholdDetector>(100)); },
                  "不正なプロファイルを受理した");
}

} // namespace

// {
//   責務: [main: 安全な勝ち切り状態機械の検証を順に実行する],
//   処理: [1: 各検証を実行する] [2: 失敗があれば理由を表示して失敗とする],
//   引数: [],
//   戻り値: [終了コード: 全件成功で0、失敗で1]
// }
int main() {
    try {
        test_profile_validation();
        test_observation_validation();
        test_detector_interface();
        test_hysteresis_promotion();
        test_detection_requires_confidence_and_advantage();
        test_conversion_hysteresis();
        test_convert_keep_band();
        test_danger_rollback();
        test_false_positive_recovery();
        test_safety_invariant_random();
        test_deterministic_replay();
        test_telemetry_json();
        test_invalid_construction();
    } catch (const std::exception& error) {
        std::cerr << "safe_conversion_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "safe_conversion_test passed\n";
    return 0;
}
