#include "kadoka/safe_conversion/safe_conversion.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>

namespace kadoka::safe_conversion {

namespace {

// 値が有限で、0以上1以下かを調べる
bool in_unit_interval(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

// 値が有限で、0以上かを調べる
bool is_non_negative_finite(double value) {
    return std::isfinite(value) && value >= 0.0;
}

/*
{
  "責務": { "validate_config": "閾値と確認期間が有効範囲内かを検査する" },
  "処理": [
    "ミスの閾値を検査する（exit は 0 以上、enter は 0 より大きく 1 以下、exit は enter 以下）",
    "危険の上限と勝ち筋の下限を検査する",
    "連続手数が 1 以上かを検査する"
  ],
  "引数": { "config": "検査する閾値" },
  "戻り値": {},
  "副作用": {},
  "エラー": { "invalid_argument": "閾値が有効範囲外" },
  "補足": []
}
*/
void validate_config(const ConversionConfig& config) {
    if (!in_unit_interval(config.mistake_enter) || config.mistake_enter <= 0.0) {
        throw std::invalid_argument("mistake_enter は 0 より大きく 1 以下である必要があります");
    }
    if (!in_unit_interval(config.mistake_exit) || config.mistake_exit > config.mistake_enter) {
        throw std::invalid_argument("mistake_exit は 0 以上 mistake_enter 以下である必要があります");
    }
    if (config.pressure_confirm_plies == 0 || config.convert_confirm_plies == 0) {
        throw std::invalid_argument("確認期間の連続手数は 1 以上である必要があります");
    }
    if (!in_unit_interval(config.danger_cap)) {
        throw std::invalid_argument("danger_cap は 0 以上 1 以下である必要があります");
    }
    if (!in_unit_interval(config.win_lower_bound_min)) {
        throw std::invalid_argument("win_lower_bound_min は 0 以上 1 以下である必要があります");
    }
    if (!in_unit_interval(config.forced_loss_probability_min)) {
        throw std::invalid_argument("forced_loss_probability_min は 0 以上 1 以下である必要があります");
    }
}

/*
{
  "責務": { "validate_input": "1手分の入力が有効範囲内かを検査する" },
  "処理": [
    "ミスの強さを検査する",
    "危険と勝ち筋の信頼下限を検査する"
  ],
  "引数": { "input": "検査する入力" },
  "戻り値": {},
  "副作用": {},
  "エラー": { "invalid_argument": "値が有効範囲外" },
  "補足": []
}
*/
void validate_input(const ConversionInput& input) {
    if (!in_unit_interval(input.mistake.strength)) {
        throw std::invalid_argument("ミスの強さは 0 以上 1 以下である必要があります");
    }
    if (!in_unit_interval(input.catastrophic_risk)) {
        throw std::invalid_argument("致命的な危険は 0 以上 1 以下である必要があります");
    }
    if (!in_unit_interval(input.win_lower_bound)) {
        throw std::invalid_argument("勝ち筋の信頼下限は 0 以上 1 以下である必要があります");
    }
    if (!in_unit_interval(input.opponent_forced_loss_probability)) {
        throw std::invalid_argument("相手の強制負け確率は 0 以上 1 以下である必要があります");
    }
}

/*
{
  "責務": { "validate_candidates": "候補手と同等の幅が有効範囲内かを検査する" },
  "処理": ["同等の幅を検査する", "候補が空でないこと、値域、識別子が空でなく重複しないことを検査する"],
  "引数": { "candidates": "候補手", "selection": "同等と見なす幅" },
  "戻り値": {},
  "副作用": {},
  "エラー": { "invalid_argument": "範囲外、候補が空、識別子が空か重複" },
  "補足": []
}
*/
void validate_candidates(const std::vector<MoveCandidate>& candidates, const SelectionConfig& selection) {
    if (!in_unit_interval(selection.retention_tolerance) || !in_unit_interval(selection.risk_tolerance)) {
        throw std::invalid_argument("同等と見なす幅は 0 以上 1 以下である必要があります");
    }
    if (candidates.empty()) {
        throw std::invalid_argument("候補手は 1 件以上必要です");
    }
    std::set<std::string> ids;
    for (const MoveCandidate& candidate : candidates) {
        if (!in_unit_interval(candidate.catastrophic_risk) || !in_unit_interval(candidate.win_lower_bound)) {
            throw std::invalid_argument("候補の危険と下限は 0 以上 1 以下である必要があります");
        }
        if (candidate.move_id.empty() || !ids.insert(candidate.move_id).second) {
            throw std::invalid_argument("候補の識別子は空でなく重複しない必要があります");
        }
    }
}

/*
{
  "責務": { "format_double": "数値を telemetry 用の固定精度の文字列にする" },
  "処理": ["17桁の有効数字で書く"],
  "引数": { "value": "書く数値（有限）" },
  "戻り値": { "text": "数値の文字列" },
  "副作用": {},
  "エラー": { "invalid_argument": "数値が有限でない" },
  "補足": []
}
*/
std::string format_double(double value) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument("telemetry の数値は有限である必要があります");
    }
    std::ostringstream out;
    out.precision(17);
    out << value;
    return out.str();
}

/*
{
  "責務": { "reason_name": "遷移の理由の機械名を返す" },
  "処理": ["理由を対応する英語の機械名へ変える"],
  "引数": { "reason": "遷移の理由" },
  "戻り値": { "name": "機械名" },
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
const char* reason_name(TransitionReason reason) {
    switch (reason) {
    case TransitionReason::Hold:
        return "hold";
    case TransitionReason::MistakeConfirmed:
        return "mistake_confirmed";
    case TransitionReason::MistakeLost:
        return "mistake_lost";
    case TransitionReason::ConversionConfirmed:
        return "conversion_confirmed";
    case TransitionReason::ConversionLost:
        return "conversion_lost";
    case TransitionReason::DangerRollback:
        return "danger_rollback";
    }
    return "hold";
}

/*
{
  "責務": { "fallback_name": "安全側へ戻した理由の機械名を返す" },
  "処理": ["理由を対応する英語の機械名へ変える"],
  "引数": { "fallback": "安全側へ戻した理由" },
  "戻り値": { "name": "機械名" },
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
const char* fallback_name(FallbackReason fallback) {
    switch (fallback) {
    case FallbackReason::None:
        return "none";
    case FallbackReason::DangerRise:
        return "danger_rise";
    case FallbackReason::ConversionLost:
        return "conversion_lost";
    }
    return "none";
}

} // namespace

const char* mode_name(Mode mode) {
    switch (mode) {
    case Mode::Survive:
        return "survive";
    case Mode::Pressure:
        return "pressure";
    case Mode::Convert:
        return "convert";
    }
    return "survive";
}

MistakeSignal ScaledMistakeDetector::detect(const MistakeEvidence& evidence) const {
    if (!is_non_negative_finite(evidence.regret_cp) || !is_non_negative_finite(evidence.tactical_drop_cp)) {
        throw std::invalid_argument("regret_cp と tactical_drop_cp は 0 以上の有限値である必要があります");
    }
    if (!in_unit_interval(evidence.confidence)) {
        throw std::invalid_argument("confidence は 0 以上 1 以下である必要があります");
    }
    MistakeSignal signal;
    signal.forced_loss = evidence.forced_loss_entered;
    // 強制負けの圏へ入った手は、信頼度に関わらず最大のミスとする
    if (evidence.forced_loss_entered) {
        signal.strength = 1.0;
        return signal;
    }
    // regret と悪化量の大きい方を基準の cp で正規化し、1 で頭打ちにする
    const double worst_cp = std::max(evidence.regret_cp, evidence.tactical_drop_cp);
    const double normalized = std::min(1.0, worst_cp / kMistakeScaleCp);
    signal.strength = normalized * evidence.confidence;
    return signal;
}

// 着手の評価値・駒得・玉の安全度から、ミスの根拠を純粋に作る
MistakeEvidence build_mistake_evidence(const MoveEvaluationInput& input) {
    const double values[] = {
        input.best_cp,
        input.played_cp,
        input.material_before_cp,
        input.material_after_cp,
        input.king_safety_before_cp,
        input.king_safety_after_cp,
    };
    for (const double value : values) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("評価値・駒得・玉の安全度は有限値である必要があります");
        }
    }
    if (!in_unit_interval(input.confidence)) {
        throw std::invalid_argument("confidence は 0 以上 1 以下である必要があります");
    }
    MistakeEvidence evidence;
    // 最善手との差のうち負でない部分を regret とする
    evidence.regret_cp = std::max(0.0, input.best_cp - input.played_cp);
    // 駒得と玉の安全度の減少分（負でない部分）のうち大きい方を悪化量とする
    const double material_drop = std::max(0.0, input.material_before_cp - input.material_after_cp);
    const double king_safety_drop = std::max(0.0, input.king_safety_before_cp - input.king_safety_after_cp);
    evidence.tactical_drop_cp = std::max(material_drop, king_safety_drop);
    evidence.forced_loss_entered = input.forced_loss_entered;
    evidence.confidence = input.confidence;
    return evidence;
}

// 複数評価器の着手評価の一致を純粋に評価し、高信頼の不一致を判定する
EvaluatorAgreement assess_evaluator_agreement(const std::vector<EvaluatorVerdict>& verdicts,
                                              const AgreementConfig& config) {
    if (verdicts.size() < 2) {
        throw std::invalid_argument("評価器は 2 つ以上必要です");
    }
    if (!in_unit_interval(config.min_confidence) || !is_non_negative_finite(config.disagreement_spread_cp)) {
        throw std::invalid_argument("不一致の閾値は範囲内の有限値である必要があります");
    }
    double lowest_cp = verdicts.front().score_cp;
    double highest_cp = verdicts.front().score_cp;
    double lowest_confidence = 1.0;
    for (const EvaluatorVerdict& verdict : verdicts) {
        if (!std::isfinite(verdict.score_cp)) {
            throw std::invalid_argument("評価値は有限値である必要があります");
        }
        if (!in_unit_interval(verdict.confidence)) {
            throw std::invalid_argument("評価器の信頼度は 0 以上 1 以下である必要があります");
        }
        lowest_cp = std::min(lowest_cp, verdict.score_cp);
        highest_cp = std::max(highest_cp, verdict.score_cp);
        lowest_confidence = std::min(lowest_confidence, verdict.confidence);
    }
    EvaluatorAgreement agreement;
    agreement.spread_cp = highest_cp - lowest_cp;
    // 開きを kMistakeScaleCp で正規化し、1 で頭打ちにして一致の信頼度を下げる
    const double spread_ratio = std::min(1.0, agreement.spread_cp / kMistakeScaleCp);
    agreement.confidence = lowest_confidence * (1.0 - spread_ratio);
    // 全評価器が信頼でき、かつ開きが閾値以上（0 より大きい）の時だけ高信頼の不一致とする
    agreement.high_confidence_disagreement = lowest_confidence >= config.min_confidence && agreement.spread_cp > 0.0 &&
                                             agreement.spread_cp >= config.disagreement_spread_cp;
    return agreement;
}

ConversionConfig default_conversion_config() {
    return ConversionConfig{};
}

bool is_safe_conversion(const ConversionInput& input, const ConversionConfig& config) {
    // 致命的な危険が許容上限を超えたら、勝ち筋があっても安全ではない
    if (input.catastrophic_risk > config.danger_cap) {
        return false;
    }
    if (input.forced_win) {
        return true;
    }
    // 大きな有利が続いた上で、勝ち筋の下限か相手の強制負け確率のどちらかが十分に高いことを求める
    const bool confident = input.win_lower_bound >= config.win_lower_bound_min ||
                           input.opponent_forced_loss_probability >= config.forced_loss_probability_min;
    return confident && input.advantage_plies >= config.min_advantage_plies;
}

// 有利が大きいまま続いた手数を数える
std::size_t update_advantage_plies(std::size_t previous_plies, double advantage_cp, double large_advantage_cp) {
    if (!std::isfinite(advantage_cp) || !std::isfinite(large_advantage_cp) || large_advantage_cp <= 0.0) {
        throw std::invalid_argument("有利は有限値、閾値は 0 より大きい有限値である必要があります");
    }
    return advantage_cp >= large_advantage_cp ? previous_plies + 1 : 0;
}

// 勝率の標本から、下側の平均（下限）と致命的な標本の割合（危険）を求める
OutcomeBounds estimate_outcome_bounds(std::vector<double> win_samples, const OutcomeBoundConfig& config) {
    if (!in_unit_interval(config.tail_alpha) || config.tail_alpha <= 0.0 ||
        !in_unit_interval(config.catastrophic_win_probability)) {
        throw std::invalid_argument("下側の割合と致命的な勝率の閾値が範囲外です");
    }
    if (win_samples.empty() || !std::all_of(win_samples.begin(), win_samples.end(), in_unit_interval)) {
        throw std::invalid_argument("勝率の標本は 1 件以上で、各値は 0 以上 1 以下である必要があります");
    }
    std::sort(win_samples.begin(), win_samples.end());
    const double count = static_cast<double>(win_samples.size());
    // 浮動小数の誤差で件数が1つ増えないよう、微小値を引いてから切り上げる
    const std::size_t tail =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(config.tail_alpha * count - 1e-9)));
    double tail_sum = 0.0;
    for (std::size_t i = 0; i < tail; ++i) {
        tail_sum += win_samples[i];
    }
    const auto catastrophic = std::count_if(win_samples.begin(), win_samples.end(), [&config](double value) {
        return value <= config.catastrophic_win_probability;
    });
    OutcomeBounds bounds;
    bounds.win_lower_bound = tail_sum / static_cast<double>(tail);
    bounds.catastrophic_risk = static_cast<double>(catastrophic) / count;
    return bounds;
}

// 現在のモードの方針で候補手を1つ選ぶ
MoveSelection select_move(Mode mode, const std::vector<MoveCandidate>& candidates, const ConversionConfig& config,
                          const SelectionConfig& selection) {
    validate_config(config);
    validate_candidates(candidates, selection);

    // 危険が許容上限以下の候補だけを対象にする
    std::vector<std::size_t> pool;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i].catastrophic_risk <= config.danger_cap) {
            pool.push_back(i);
        }
    }
    const auto safest = [](const MoveCandidate& a, const MoveCandidate& b) {
        return std::tie(a.catastrophic_risk, b.win_lower_bound, a.opponent_safe_replies, a.move_id) <
               std::tie(b.catastrophic_risk, a.win_lower_bound, b.opponent_safe_replies, b.move_id);
    };
    const auto best_of = [&candidates](const std::vector<std::size_t>& indices, const auto& better) {
        return *std::min_element(indices.begin(), indices.end(),
                                 [&](std::size_t a, std::size_t b) { return better(candidates[a], candidates[b]); });
    };

    MoveSelection result;
    if (pool.empty()) {
        // 全候補が危険なら、攻めの方針を使わず危険が最小の手を選ぶ
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            pool.push_back(i);
        }
        result.index = best_of(pool, safest);
        result.least_bad = true;
        return result;
    }

    if (mode == Mode::Survive) {
        result.index = best_of(pool, safest);
        return result;
    }

    if (mode == Mode::Pressure) {
        // 有利が最大の手を基準にして、危険を増やさず有利を保つ手の中から応手を狭める
        const MoveCandidate& reference = candidates[best_of(pool, [](const MoveCandidate& a, const MoveCandidate& b) {
            return std::tie(b.win_lower_bound, a.catastrophic_risk, a.move_id) <
                   std::tie(a.win_lower_bound, b.catastrophic_risk, b.move_id);
        })];
        std::vector<std::size_t> retained;
        for (const std::size_t i : pool) {
            if (candidates[i].catastrophic_risk <= reference.catastrophic_risk &&
                candidates[i].win_lower_bound >= reference.win_lower_bound - selection.retention_tolerance) {
                retained.push_back(i);
            }
        }
        result.index = best_of(retained, [](const MoveCandidate& a, const MoveCandidate& b) {
            return std::tie(a.opponent_safe_replies, a.catastrophic_risk, b.win_lower_bound, a.move_id) <
                   std::tie(b.opponent_safe_replies, b.catastrophic_risk, a.win_lower_bound, b.move_id);
        });
        return result;
    }

    // CONVERT: 安全性が同等な手の中で、強制勝ち、確実さ、短さの順に選ぶ
    double min_risk = 1.0;
    for (const std::size_t i : pool) {
        min_risk = std::min(min_risk, candidates[i].catastrophic_risk);
    }
    std::vector<std::size_t> equivalent;
    for (const std::size_t i : pool) {
        if (candidates[i].catastrophic_risk <= min_risk + selection.risk_tolerance) {
            equivalent.push_back(i);
        }
    }
    result.index = best_of(equivalent, [](const MoveCandidate& a, const MoveCandidate& b) {
        if (a.forced_win != b.forced_win) {
            return a.forced_win;
        }
        // 強制勝ち同士は手数だけで比べ、それ以外は下限を先に比べる
        const double a_bound = a.forced_win ? 1.0 : a.win_lower_bound;
        const double b_bound = b.forced_win ? 1.0 : b.win_lower_bound;
        return std::tie(b_bound, a.win_distance_plies, a.catastrophic_risk, a.move_id) <
               std::tie(a_bound, b.win_distance_plies, b.catastrophic_risk, b.move_id);
    });
    return result;
}

ConversionStep step(const ConversionState& state, const ConversionInput& input, const ConversionConfig& config) {
    validate_config(config);
    validate_input(input);

    ConversionStep result;
    ConversionState next = state;
    next.ply = state.ply + 1;
    TransitionReason reason = TransitionReason::Hold;
    FallbackReason fallback = FallbackReason::None;
    const double strength = input.mistake.strength;
    const bool conversion_ok = is_safe_conversion(input, config);

    if (input.catastrophic_risk > config.danger_cap) {
        // 危険が上限を超えたら攻めを続けず、1段階だけ安全側へ戻す
        fallback = FallbackReason::DangerRise;
        next.mistake_streak = 0;
        next.calm_streak = 0;
        next.convert_streak = 0;
        if (state.mode == Mode::Convert) {
            next.mode = Mode::Pressure;
            reason = TransitionReason::DangerRollback;
        } else if (state.mode == Mode::Pressure) {
            next.mode = Mode::Survive;
            reason = TransitionReason::DangerRollback;
        }
    } else if (state.mode == Mode::Survive) {
        // 閾値以上の手は連続数を増やし、閾値未満の手は解消する。閾値の帯の中では連続数を保つ（hysteresis）
        if (strength >= config.mistake_enter) {
            ++next.mistake_streak;
        } else if (strength < config.mistake_exit) {
            next.mistake_streak = 0;
        }
        if (next.mistake_streak >= config.pressure_confirm_plies) {
            next.mode = Mode::Pressure;
            reason = TransitionReason::MistakeConfirmed;
            next.mistake_streak = 0;
            next.calm_streak = 0;
        }
    } else if (state.mode == Mode::Pressure) {
        // ミスの解消の連続数と、安全な勝ち筋の連続数を並行して数える
        if (strength < config.mistake_exit && !input.mistake.forced_loss) {
            ++next.calm_streak;
        } else {
            next.calm_streak = 0;
        }
        if (conversion_ok) {
            ++next.convert_streak;
        } else {
            next.convert_streak = 0;
        }
        if (next.convert_streak >= config.convert_confirm_plies) {
            next.mode = Mode::Convert;
            reason = TransitionReason::ConversionConfirmed;
            next.convert_streak = 0;
            next.calm_streak = 0;
        } else if (next.calm_streak >= config.pressure_confirm_plies) {
            next.mode = Mode::Survive;
            reason = TransitionReason::MistakeLost;
            next.calm_streak = 0;
            next.convert_streak = 0;
        }
    } else {
        // CONVERT では、安全な勝ち筋の条件が崩れたら PRESSURE へ戻す
        if (!conversion_ok) {
            next.mode = Mode::Pressure;
            reason = TransitionReason::ConversionLost;
            fallback = FallbackReason::ConversionLost;
            next.convert_streak = 0;
            next.calm_streak = 0;
        }
    }

    result.next = next;
    result.telemetry.ply = next.ply;
    result.telemetry.mode_before = state.mode;
    result.telemetry.mode_after = next.mode;
    result.telemetry.reason = reason;
    result.telemetry.fallback = fallback;
    result.telemetry.safety_margin = config.danger_cap - input.catastrophic_risk;
    result.telemetry.detected_regret = strength;
    result.telemetry.conversion_confidence =
        input.forced_win ? 1.0 : std::max(input.win_lower_bound, input.opponent_forced_loss_probability);
    return result;
}

std::string telemetry_to_json_line(const SafeConversionTelemetry& record) {
    std::ostringstream out;
    out << "{\"schema\":\"" << kSafeConversionTelemetrySchema << "\""
        << ",\"ply\":" << record.ply << ",\"mode_before\":\"" << mode_name(record.mode_before) << "\""
        << ",\"mode_after\":\"" << mode_name(record.mode_after) << "\""
        << ",\"reason\":\"" << reason_name(record.reason) << "\""
        << ",\"fallback\":\"" << fallback_name(record.fallback) << "\""
        << ",\"safety_margin\":" << format_double(record.safety_margin)
        << ",\"detected_regret\":" << format_double(record.detected_regret)
        << ",\"conversion_confidence\":" << format_double(record.conversion_confidence) << "}";
    return out.str();
}

} // namespace kadoka::safe_conversion
