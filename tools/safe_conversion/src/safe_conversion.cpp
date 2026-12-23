#include "kadoka/safe_conversion/safe_conversion.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::safe_conversion {

namespace {

// 連続手数の上限。これを超えても判定は変わらないため、オーバーフローを避けて飽和させる
constexpr int kStreakLimit = 1000000;

/*
{
  "責務": { "in_unit_interval": "値が有限で [0, 1] の範囲にあるかを判定する" },
  "処理": ["有限かを確かめる", "0以上1以下かを確かめる"],
  "引数": { "value": "判定する値" },
  "戻り値": { "ok": "範囲内なら真" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool in_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

} // namespace

/*
{
  "責務": { "to_string(Mode)": "状態を telemetry 用の識別子にする" },
  "引数": { "mode": "変換する状態" },
  "戻り値": { "text": "survive・pressure・convert のいずれか" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string_view to_string(const Mode mode) noexcept {
    switch (mode) {
    case Mode::survive:
        return "survive";
    case Mode::pressure:
        return "pressure";
    case Mode::convert:
        return "convert";
    }
    return "unknown";
}

/*
{
  "責務": { "to_string(TransitionReason)": "遷移理由を telemetry 用の識別子にする" },
  "引数": { "reason": "変換する遷移理由" },
  "戻り値": { "text": "遷移理由の識別子" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string_view to_string(const TransitionReason reason) noexcept {
    switch (reason) {
    case TransitionReason::none:
        return "none";
    case TransitionReason::mistake_confirmed:
        return "mistake_confirmed";
    case TransitionReason::mistake_cleared:
        return "mistake_cleared";
    case TransitionReason::conversion_confirmed:
        return "conversion_confirmed";
    case TransitionReason::advantage_lost:
        return "advantage_lost";
    case TransitionReason::danger_soft_rollback:
        return "danger_soft_rollback";
    case TransitionReason::danger_hard_rollback:
        return "danger_hard_rollback";
    }
    return "unknown";
}

/*
{
  "責務": { "to_string(FallbackReason)": "フォールバック理由を telemetry 用の識別子にする" },
  "引数": { "reason": "変換するフォールバック理由" },
  "戻り値": { "text": "フォールバック理由の識別子" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string_view to_string(const FallbackReason reason) noexcept {
    switch (reason) {
    case FallbackReason::none:
        return "none";
    case FallbackReason::mistake_unconfirmed:
        return "mistake_unconfirmed";
    case FallbackReason::conversion_unconfirmed:
        return "conversion_unconfirmed";
    case FallbackReason::advantage_below_keep:
        return "advantage_below_keep";
    case FallbackReason::danger_over_convert_limit:
        return "danger_over_convert_limit";
    case FallbackReason::danger_over_cap:
        return "danger_over_cap";
    }
    return "unknown";
}

/*
{
  "責務": { "RegretThresholdDetector": "検出する regret の下限を設定する" },
  "処理": ["閾値が1以上かを検証する", "閾値を保持する"],
  "引数": { "regret_threshold_cp": "検出する regret の下限（1以上）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "閾値が1未満の時" }
}
*/
RegretThresholdDetector::RegretThresholdDetector(const int regret_threshold_cp) {
    if (regret_threshold_cp < 1)
        throw std::invalid_argument("regret の閾値は1以上にしてください");
    regret_threshold_cp_ = regret_threshold_cp;
}

/*
{
  "責務": { "name": "検出器の名前を返す" },
  "戻り値": { "name": "regret_threshold_v1" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string_view RegretThresholdDetector::name() const noexcept {
    return "regret_threshold_v1";
}

/*
{
  "責務": { "detect": "強制負けの域、または regret の閾値超過で検出する" },
  "処理": ["相手が強制負けの域にあれば検出する", "regret が閾値以上なら検出する", "信頼度を添える"],
  "引数": { "observation": "検証済みの入力" },
  "戻り値": { "signal": "検出結果" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
MistakeSignal RegretThresholdDetector::detect(const Observation& observation) const {
    // 強制負けの域に入った手は、regret の大きさによらずミスとして扱う
    const bool detected = observation.opponent_forced_loss || observation.opponent_regret_cp >= regret_threshold_cp_;
    return MistakeSignal{detected, observation.detector_confidence};
}

/*
{
  "責務": { "reference_profile": "決定的な参照プロファイルを返す" },
  "処理": ["固定の閾値と確認回数を返す（乱数や時刻を使わない）"],
  "戻り値": { "profile": "参照プロファイル" },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["閾値の値は仮の値（#380）。実測後に定義する"]
}
*/
SafeConversionProfile reference_profile() {
    SafeConversionProfile profile;
    profile.name = "katai_safe_conversion_reference_v1";
    profile.detector_min_confidence = 0.6; // 仮の値（#380）
    profile.confirm_plies = 3;             // 仮の値（#380）
    profile.release_plies = 4;             // 仮の値（#380）
    profile.danger_cap = 0.2;              // 仮の値（#380）
    profile.convert_danger_max = 0.05;     // 仮の値（#380）
    profile.convert_advantage_cp = 500;    // 仮の値（#380）
    profile.keep_advantage_cp = 200;       // 仮の値（#380）
    profile.convert_min_confidence = 0.8;  // 仮の値（#380）
    return profile;
}

/*
{
  "責務": { "validate_profile": "プロファイルの値域と大小関係を検証する" },
  "処理": [
    "名前が空でないかを確かめる",
    "確率・危険度が [0, 1] にあるかを確かめる",
    "確認回数が1以上かを確かめる",
    "convert_danger_max が danger_cap 以下、keep_advantage_cp が convert_advantage_cp 以下かを確かめる"
  ],
  "引数": { "profile": "検証するプロファイル" },
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "値域または大小関係に違反する時" }
}
*/
void validate_profile(const SafeConversionProfile& profile) {
    if (profile.name.empty())
        throw std::invalid_argument("プロファイル名が空です");
    if (!in_unit_interval(profile.detector_min_confidence))
        throw std::invalid_argument("detector_min_confidence は [0, 1] にしてください");
    if (profile.confirm_plies < 1 || profile.release_plies < 1)
        throw std::invalid_argument("確認回数と解除回数は1以上にしてください");
    if (!in_unit_interval(profile.danger_cap))
        throw std::invalid_argument("danger_cap は [0, 1] にしてください");
    if (!in_unit_interval(profile.convert_danger_max) || profile.convert_danger_max > profile.danger_cap)
        throw std::invalid_argument("convert_danger_max は [0, danger_cap] にしてください");
    if (profile.keep_advantage_cp < 0 || profile.keep_advantage_cp > profile.convert_advantage_cp)
        throw std::invalid_argument("keep_advantage_cp は [0, convert_advantage_cp] にしてください");
    if (!in_unit_interval(profile.convert_min_confidence))
        throw std::invalid_argument("convert_min_confidence は [0, 1] にしてください");
}

/*
{
  "責務": { "validate_observation": "1手分の入力の値域を検証する" },
  "処理": [
    "信頼度と危険度が有限で [0, 1] にあるかを確かめる",
    "opponent_regret_cp が 0 以上かを確かめる"
  ],
  "引数": { "observation": "検証する入力" },
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "値域に違反する時" }
}
*/
void validate_observation(const Observation& observation) {
    if (!in_unit_interval(observation.detector_confidence))
        throw std::invalid_argument("detector_confidence は [0, 1] にしてください");
    if (!in_unit_interval(observation.danger))
        throw std::invalid_argument("danger は [0, 1] にしてください");
    if (!in_unit_interval(observation.conversion_confidence))
        throw std::invalid_argument("conversion_confidence は [0, 1] にしてください");
    if (observation.opponent_regret_cp < 0)
        throw std::invalid_argument("opponent_regret_cp は0以上にしてください");
}

/*
{
  "責務": { "to_json": "StepRecord を1行の JSON 文字列にする（キーの順序は固定）" },
  "処理": ["フィールドを固定の順に並べる", "列挙値は識別子の文字列にする", "実数は固定の桁数で書く"],
  "引数": { "record": "変換する記録" },
  "戻り値": { "json": "1行の JSON 文字列" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string to_json(const StepRecord& record) {
    std::ostringstream out;
    // 同じ値なら同じ文字列になるよう、実数の桁数を固定する
    out << std::fixed << std::setprecision(6);
    out << "{\"mode_before\":\"" << to_string(record.mode_before) << "\""
        << ",\"mode_after\":\"" << to_string(record.mode_after) << "\""
        << ",\"reason\":\"" << to_string(record.reason) << "\""
        << ",\"fallback\":\"" << to_string(record.fallback) << "\""
        << ",\"safety_margin\":" << record.safety_margin << ",\"opponent_regret_cp\":" << record.opponent_regret_cp
        << ",\"detected\":" << (record.detected ? "true" : "false")
        << ",\"conversion_confidence\":" << record.conversion_confidence
        << ",\"mistake_streak\":" << record.mistake_streak << ",\"conversion_streak\":" << record.conversion_streak
        << ",\"clear_streak\":" << record.clear_streak
        << ",\"attack_permitted\":" << (record.attack_permitted ? "true" : "false") << "}";
    return out.str();
}

/*
{
  "責務": { "SafeConversionController": "プロファイルと検出器を受け取り、初期状態 SURVIVE で始める" },
  "処理": ["プロファイルを検証する", "検出器が空でないかを確かめる", "状態と連続手数を初期化する"],
  "引数": {
    "profile": "閾値と確認回数",
    "detector": "相手のミスの検出器（空は不可）"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "プロファイルが値域に違反する時、または検出器が空の時"
  }
}
*/
SafeConversionController::SafeConversionController(SafeConversionProfile profile,
                                                   std::shared_ptr<const OpponentMistakeDetector> detector)
    : profile_(std::move(profile)), detector_(std::move(detector)) {
    validate_profile(profile_);
    if (!detector_)
        throw std::invalid_argument("検出器が空です");
}

/*
{
  "責務": { "step": "1手分の入力で状態を1段進め、記録を返す" },
  "処理": [
    "入力の値域を検証する",
    "検出器を呼び、信頼度の下限と評価の保持条件で有効な検出を決める",
    "有効な検出・勝ち筋の条件の連続手数を更新する",
    "危険度の上限を超えていれば、CONVERT・PRESSURE から即時に戻す",
    "危険度が上限内なら、確認回数に達した昇格を行う",
    "遷移後の状態と判断材料を記録して返す"
  ],
  "引数": { "observation": "1手分の入力" },
  "戻り値": { "record": "この手の状態遷移と判断材料" },
  "副作用": "状態と連続手数を更新する",
  "エラー": { "std::invalid_argument": "入力が値域に違反する時（状態は変わらない）" }
}
*/
StepRecord SafeConversionController::step(const Observation& observation) {
    // 状態を変える前に入力を検証する
    validate_observation(observation);

    // 検出器の単発の判定。検出器の信頼度も値域を確かめてから使う
    const MistakeSignal signal = detector_->detect(observation);
    if (!in_unit_interval(signal.confidence))
        throw std::invalid_argument("検出器の信頼度は [0, 1] にしてください");

    // 有効な検出は、検出があり、信頼度が下限以上で、評価が保持下限以上の時だけ
    const bool detected = signal.detected && signal.confidence >= profile_.detector_min_confidence &&
                          observation.advantage_cp >= profile_.keep_advantage_cp;

    // 勝ち筋の条件。危険度が CONVERT の上限以下で、証明済みか、評価と信頼度が十分であること
    const bool criteria =
        observation.danger <= profile_.convert_danger_max &&
        (observation.forced_win || (observation.advantage_cp >= profile_.convert_advantage_cp &&
                                    observation.conversion_confidence >= profile_.convert_min_confidence));

    // 連続手数を更新する。途切れたら0に戻す
    mistake_streak_ = detected ? std::min(mistake_streak_ + 1, kStreakLimit) : 0;
    clear_streak_ = detected ? 0 : std::min(clear_streak_ + 1, kStreakLimit);
    conversion_streak_ = criteria ? std::min(conversion_streak_ + 1, kStreakLimit) : 0;

    StepRecord record;
    record.mode_before = mode_;
    record.safety_margin = profile_.danger_cap - observation.danger;
    record.opponent_regret_cp = observation.opponent_regret_cp;
    record.detected = detected;
    record.conversion_confidence = observation.conversion_confidence;
    record.mistake_streak = mistake_streak_;
    record.conversion_streak = conversion_streak_;
    record.clear_streak = clear_streak_;

    Mode next = mode_;
    if (observation.danger > profile_.danger_cap) {
        // 絶対上限超過。攻撃を止め、確認を待たずに SURVIVE へ戻す
        if (mode_ != Mode::survive)
            record.reason = TransitionReason::danger_hard_rollback;
        next = Mode::survive;
        record.fallback = FallbackReason::danger_over_cap;
    } else if (observation.danger > profile_.convert_danger_max) {
        // CONVERT の上限超過。CONVERT は即時に PRESSURE へ戻し、確認を待たない
        record.fallback = FallbackReason::danger_over_convert_limit;
        if (mode_ == Mode::convert) {
            next = Mode::pressure;
            record.reason = TransitionReason::danger_soft_rollback;
        }
    } else {
        switch (mode_) {
        case Mode::survive:
            // 相手のミスが確認回数だけ続いたら PRESSURE へ進む
            if (mistake_streak_ >= profile_.confirm_plies) {
                next = Mode::pressure;
                record.reason = TransitionReason::mistake_confirmed;
            } else {
                record.fallback = FallbackReason::mistake_unconfirmed;
            }
            break;
        case Mode::pressure:
            // 勝ち筋の条件は危険の上限を含むため、確認回数に達したら CONVERT へ進める
            if (conversion_streak_ >= profile_.confirm_plies) {
                next = Mode::convert;
                record.reason = TransitionReason::conversion_confirmed;
            } else if (clear_streak_ >= profile_.release_plies && conversion_streak_ == 0) {
                // 検出が解除回数だけ無く、今の手で勝ち筋も成立していなければ SURVIVE へ戻す（誤検出からの復帰）。
                // 相手が普通に指しているだけの手では、勝ち筋の構築中に戻さないため条件に含める
                next = Mode::survive;
                record.reason = TransitionReason::mistake_cleared;
            } else {
                record.fallback = FallbackReason::conversion_unconfirmed;
            }
            break;
        case Mode::convert:
            // 評価が入る時の下限より低い保持下限で戻す（hysteresis）
            if (observation.advantage_cp < profile_.keep_advantage_cp) {
                next = Mode::pressure;
                record.reason = TransitionReason::advantage_lost;
                record.fallback = FallbackReason::advantage_below_keep;
            }
            break;
        }
    }

    mode_ = next;
    record.mode_after = mode_;
    // 攻撃は CONVERT の時だけ許す。CONVERT は危険度が上限内の時だけ成立する
    record.attack_permitted = mode_ == Mode::convert;
    return record;
}

/*
{
  "責務": { "mode": "現在の状態を返す" },
  "戻り値": { "mode": "現在の状態" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
Mode SafeConversionController::mode() const noexcept {
    return mode_;
}

/*
{
  "責務": { "reset": "状態と連続手数を初期値に戻す" },
  "処理": ["状態を SURVIVE にする", "連続手数を 0 にする"],
  "副作用": "内部の状態を変更する",
  "エラー": "なし"
}
*/
void SafeConversionController::reset() noexcept {
    mode_ = Mode::survive;
    mistake_streak_ = 0;
    conversion_streak_ = 0;
    clear_streak_ = 0;
}

} // namespace kadoka::safe_conversion
