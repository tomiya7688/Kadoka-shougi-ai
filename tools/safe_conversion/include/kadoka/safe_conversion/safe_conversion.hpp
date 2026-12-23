#pragma once

/* { "責務": "相手のミスを検出し、安全性を保ったまま勝ちへ変換する SURVIVE / PRESSURE / CONVERT の状態遷移を提供する", "依存": "標準ライブラリのみ" } */

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

namespace kadoka::safe_conversion {

/* { "責務": "Mode: 安全な勝ち切りの状態を表す", "値": { "Survive": "負けない優先の通常状態", "Pressure": "相手のミスを検出したが勝ちが未確定の状態", "Convert": "安全な勝ち筋が確立した状態" } } */
enum class Mode : std::uint8_t { Survive, Pressure, Convert };

/* { "責務": "TransitionReason: 状態が変わった理由、または変わらなかった理由（Hold）を表す", "値": { "Hold": "状態を変えない", "MistakeConfirmed": "相手のミスが確認回数だけ連続した（Survive から Pressure）", "MistakeReleased": "ミスが解消して静穏な手数が続いた（Pressure から Survive）", "ConversionConfirmed": "転換条件が確認回数だけ連続した（Pressure から Convert）", "ConversionCriteriaLost": "転換条件が崩れた（Convert から Pressure）", "DangerRollback": "危険の上限を超えた（任意から Survive）" } } */
enum class TransitionReason : std::uint8_t {
    Hold,
    MistakeConfirmed,
    MistakeReleased,
    ConversionConfirmed,
    ConversionCriteriaLost,
    DangerRollback
};

/* { "責務": "FallbackReason: 攻めへ進めなかった、または安全側へ戻した理由を表す", "値": { "None": "理由なし", "RiskLimitExceeded": "壊滅的な危険が上限を超えた", "InsufficientConfirmation": "確認回数に届いていない", "ConversionCriteriaNotMet": "安全な転換条件を満たしていない" } } */
enum class FallbackReason : std::uint8_t {
    None,
    RiskLimitExceeded,
    InsufficientConfirmation,
    ConversionCriteriaNotMet
};

/* { "責務": "Observation: 1手ごとに与えられる局面の信号。すべて呼び出し側が算出する", "フィールド": { "catastrophic_risk": "壊滅的な危険度 [0, 1]。上限を超えると安全側へ戻す", "safety_margin": "安全マージン [0, 1]。高いほど安全", "opponent_regret": "相手の直前の手の後悔（最善応手との差）。0 以上の有限値", "conversion_confidence": "勝ち筋の信頼度 [0, 1]", "winning_route_established": "強制勝ち・詰み・安定した大優勢などの勝ち筋が確立したか" } } */
struct Observation {
    double catastrophic_risk = 0.0;
    double safety_margin = 0.0;
    double opponent_regret = 0.0;
    double conversion_confidence = 0.0;
    bool winning_route_established = false;
};

/* { "責務": "Config: 状態遷移の閾値と確認回数。すべて呼び出し側が与える", "フィールド": { "risk_limit": "壊滅的な危険度の上限 [0, 1]。超えた手は全状態で Survive へ戻す", "min_safety_margin": "転換に必要な最低の安全マージン [0, 1]", "min_conversion_confidence": "転換に必要な最低の信頼度 [0, 1]", "confirm_plies": "遷移を確定する連続手数（1以上）。一時的な評価ノイズで遷移しないための hysteresis", "release_plies": "Pressure から Survive へ戻す静穏な連続手数（1以上）" } } */
struct Config {
    double risk_limit = 0.0;
    double min_safety_margin = 0.0;
    double min_conversion_confidence = 0.0;
    std::size_t confirm_plies = 1;
    std::size_t release_plies = 1;
};

/* { "責務": "deterministic_profile: 再現性のための既定の閾値と確認回数を返す。値は実測前の仮の値（#380）で、閾値は実測後に定義する", "処理": [ "固定値の Config を返す" ], "戻り値": "既定の閾値", "副作用": "なし", "エラー": "なし" } */
Config deterministic_profile();

/* { "責務": "validate_config: Config の値域と確認回数を検査する", "処理": [ "閾値が [0, 1] の有限値か確かめる", "確認回数が 1 以上か確かめる" ], "引数": { "config": "検査する設定" }, "戻り値": "なし", "副作用": "なし", "エラー": "範囲外・非有限・確認回数 0 なら invalid_argument" } */
void validate_config(const Config& config);

/* { "責務": "OpponentMistakeDetector: 相手のミス検出の交換可能なI/F。1手の観測から、直前の相手の手がミスだったかを判定する", "副作用": "なし（検出器は状態を持たない前提）" } */
class OpponentMistakeDetector {
  public:
    /* { "責務": "~OpponentMistakeDetector: 派生クラスを基底ポインタ経由で安全に破棄する", "副作用": "なし" } */
    virtual ~OpponentMistakeDetector() = default;

    /* { "責務": "is_mistake: 観測から相手のミスが起きたかを判定する", "処理": [ "観測の後悔と閾値を比べる（派生で判定を変えてよい）" ], "引数": { "observation": "検証済みの観測" }, "戻り値": "相手のミスならtrue", "副作用": "なし", "エラー": "なし" } */
    [[nodiscard]] virtual bool is_mistake(const Observation& observation) const = 0;
};

/* { "責務": "RegretThresholdDetector: 相手の直前の手の後悔が閾値以上ならミスとみなす既定の検出器", "フィールド": { "threshold_": "ミスとみなす後悔の閾値（0 以上の有限値）" } } */
class RegretThresholdDetector final : public OpponentMistakeDetector {
  public:
    /* { "責務": "RegretThresholdDetector: 後悔の閾値を受け取って検出器を作る", "処理": [ "閾値が 0 以上の有限値か確かめる" ], "引数": { "regret_threshold": "ミスとみなす後悔の閾値" }, "戻り値": "なし", "副作用": "なし", "エラー": "不正な閾値なら invalid_argument" } */
    explicit RegretThresholdDetector(double regret_threshold);

    /* { "責務": "is_mistake: 後悔が閾値以上かを判定する", "処理": [ "observation.opponent_regret と閾値を比べる" ], "引数": { "observation": "検証済みの観測" }, "戻り値": "閾値以上ならtrue", "副作用": "なし", "エラー": "なし" } */
    [[nodiscard]] bool is_mistake(const Observation& observation) const override;

  private:
    double threshold_;
};

/* { "責務": "Telemetry: 1手ごとの記録。モード、遷移理由、安全マージン、検出された後悔、転換の信頼度、退避理由を含む", "フィールド": { "mode": "この手の後のモード", "previous_mode": "この手の前のモード", "reason": "遷移の理由", "fallback": "攻めへ進めなかった理由または安全側へ戻した理由", "safety_margin": "観測の安全マージン", "opponent_regret": "観測の相手の後悔", "conversion_confidence": "観測の転換信頼度", "mistake_detected": "検出器が相手のミスとみなしたか" } } */
struct Telemetry {
    Mode mode = Mode::Survive;
    Mode previous_mode = Mode::Survive;
    TransitionReason reason = TransitionReason::Hold;
    FallbackReason fallback = FallbackReason::None;
    double safety_margin = 0.0;
    double opponent_regret = 0.0;
    double conversion_confidence = 0.0;
    bool mistake_detected = false;
};

/* { "責務": "ConversionStateMachine: 観測の列から SURVIVE / PRESSURE / CONVERT を決定的に遷移させる。危険の上限は全状態で守る", "処理": [ "update が1手分の遷移を行い Telemetry を返す" ], "フィールド": { "config_": "閾値と確認回数", "detector_": "相手のミス検出器", "mode_": "現在のモード", "mistake_streak_": "相手のミスが連続した手数", "quiet_streak_": "ミスが無い手が連続した手数", "conversion_streak_": "転換条件が連続した手数" } } */
class ConversionStateMachine {
  public:
    /* { "責務": "ConversionStateMachine: 設定と検出器を受け取り Survive の状態で始める", "処理": [ "設定を検証する", "検出器が null でないか確かめる", "状態を初期化する" ], "引数": { "config": "閾値と確認回数", "detector": "相手のミス検出器" }, "戻り値": "なし", "副作用": "なし", "エラー": "不正な設定または null の検出器で invalid_argument" } */
    ConversionStateMachine(Config config, std::unique_ptr<const OpponentMistakeDetector> detector);

    /* { "責務": "update: 1手分の観測で状態を遷移させ、記録を返す", "処理": [ "観測を検証する", "検出と転換条件を判定する", "危険の上限を超えたら Survive へ戻す", "確認回数に基づいて遷移する" ], "引数": { "observation": "1手の観測" }, "戻り値": "この手の記録", "副作用": "内部の状態と連続回数を更新する", "エラー": "不正な観測で invalid_argument" } */
    Telemetry update(const Observation& observation);

    /* { "責務": "mode: 現在のモードを返す", "戻り値": "現在のモード", "副作用": "なし", "エラー": "なし" } */
    [[nodiscard]] Mode mode() const noexcept;

    /* { "責務": "reset: Survive と連続回数の初期状態へ戻す", "副作用": "内部の状態を初期化する", "エラー": "なし" } */
    void reset() noexcept;

  private:
    Config config_;
    std::unique_ptr<const OpponentMistakeDetector> detector_;
    Mode mode_ = Mode::Survive;
    std::size_t mistake_streak_ = 0;
    std::size_t quiet_streak_ = 0;
    std::size_t conversion_streak_ = 0;
};

/* { "責務": "mode_name: モードの表示名を返す（telemetry 用）", "引数": { "mode": "対象のモード" }, "戻り値": "表示名", "副作用": "なし", "エラー": "なし" } */
std::string_view mode_name(Mode mode) noexcept;

/* { "責務": "reason_name: 遷移理由の表示名を返す（telemetry 用）", "引数": { "reason": "対象の理由" }, "戻り値": "表示名", "副作用": "なし", "エラー": "なし" } */
std::string_view reason_name(TransitionReason reason) noexcept;

/* { "責務": "fallback_name: 退避理由の表示名を返す（telemetry 用）", "引数": { "fallback": "対象の理由" }, "戻り値": "表示名", "副作用": "なし", "エラー": "なし" } */
std::string_view fallback_name(FallbackReason fallback) noexcept;

} // namespace kadoka::safe_conversion
