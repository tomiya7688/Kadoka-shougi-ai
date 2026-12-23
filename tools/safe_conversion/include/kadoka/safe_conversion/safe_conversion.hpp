#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace kadoka::safe_conversion {

/*
{
  "責務": { "Mode": "かたいやつの勝ち切り状態（SURVIVE・PRESSURE・CONVERT）を表す" },
  "フィールド": {
    "survive": "通常状態。負けないことを最優先し、無理な勝負をしない",
    "pressure": "相手のミスを検出したが、勝ちが安定していない状態",
    "convert": "安全な勝ち筋が確立した状態"
  }
}
*/
enum class Mode : std::uint8_t { survive, pressure, convert };

/*
{
  "責務": { "TransitionReason": "状態が変わった理由、または変わらなかった理由（none）を表す" },
  "フィールド": {
    "none": "状態は変わらなかった",
    "mistake_confirmed": "相手のミスが確認回数だけ連続して検出され、PRESSURE へ進んだ",
    "mistake_cleared": "相手のミスの検出が解除回数だけ連続して無く、かつ今の手で勝ち筋も成立していないため SURVIVE へ戻った（誤検出からの復帰）",
    "conversion_confirmed": "安全な勝ち筋の条件が確認回数だけ連続して成立し、CONVERT へ進んだ",
    "advantage_lost": "CONVERT 中に評価が保持下限を下回り、PRESSURE へ戻った",
    "danger_soft_rollback": "危険度が CONVERT の上限を超え、CONVERT から PRESSURE へ戻った",
    "danger_hard_rollback": "危険度が絶対上限を超え、SURVIVE へ戻った"
  }
}
*/
enum class TransitionReason : std::uint8_t {
    none,
    mistake_confirmed,
    mistake_cleared,
    conversion_confirmed,
    advantage_lost,
    danger_soft_rollback,
    danger_hard_rollback
};

/*
{
  "責務": { "FallbackReason": "攻撃へ進めなかった、または戻した理由を表す（telemetry 用）" },
  "フィールド": {
    "none": "理由となる問題は無い",
    "mistake_unconfirmed": "相手のミスの検出が確認回数に届いていない",
    "conversion_unconfirmed": "安全な勝ち筋の条件が確認回数に届いていない",
    "advantage_below_keep": "評価が保持下限を下回った",
    "danger_over_convert_limit": "危険度が CONVERT の上限を超えた",
    "danger_over_cap": "危険度が絶対上限を超えた"
  }
}
*/
enum class FallbackReason : std::uint8_t {
    none,
    mistake_unconfirmed,
    conversion_unconfirmed,
    advantage_below_keep,
    danger_over_convert_limit,
    danger_over_cap
};

/*
{
  "責務": { "to_string(Mode)": "状態を telemetry 用の英語の識別子にする" },
  "引数": { "mode": "変換する状態" },
  "戻り値": { "text": "survive・pressure・convert のいずれか" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] std::string_view to_string(Mode mode) noexcept;

/*
{
  "責務": { "to_string(TransitionReason)": "遷移理由を telemetry 用の識別子にする" },
  "引数": { "reason": "変換する遷移理由" },
  "戻り値": { "text": "遷移理由の識別子" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] std::string_view to_string(TransitionReason reason) noexcept;

/*
{
  "責務": { "to_string(FallbackReason)": "フォールバック理由を telemetry 用の識別子にする" },
  "引数": { "reason": "変換するフォールバック理由" },
  "戻り値": { "text": "フォールバック理由の識別子" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] std::string_view to_string(FallbackReason reason) noexcept;

/*
{
  "責務": { "Observation": "1手ごとに状態機械へ渡す、局面の評価の入力を表す。値は呼び出し側が計算する" },
  "フィールド": {
    "advantage_cp": "相手の着手後の、こちら側の評価値（整数。評価器の単位に合わせる）",
    "opponent_regret_cp": "相手の着手が最善応手から離れた量（0以上。反事実 regret の生成元は後続Issue）",
    "opponent_forced_loss": "相手が強制負けの域に入ったか",
    "detector_confidence": "検出根拠の信頼度（0以上1以下）",
    "danger": "危険度。catastrophic risk の上界（0以上1以下）",
    "forced_win": "勝ちが証明済みか",
    "conversion_confidence": "安全な勝ち筋の信頼度（0以上1以下）"
  },
  "補足": [
    "値の範囲が外れた入力は validate_observation が std::invalid_argument で拒否する",
    "danger は 0 が最も安全。安全確率ではない"
  ]
}
*/
struct Observation {
    int advantage_cp = 0;
    int opponent_regret_cp = 0;
    bool opponent_forced_loss = false;
    double detector_confidence = 0.0;
    double danger = 0.0;
    bool forced_win = false;
    double conversion_confidence = 0.0;
};

/*
{
  "責務": { "MistakeSignal": "相手のミスの検出器が返す1件の検出結果を表す" },
  "フィールド": {
    "detected": "ミスらしき動きを検出したか",
    "confidence": "検出結果の信頼度（0以上1以下）"
  }
}
*/
struct MistakeSignal {
    bool detected = false;
    double confidence = 0.0;
};

/*
{
  "責務": { "OpponentMistakeDetector": "相手のミスを検出する交換可能なI/Fを定める" },
  "処理": [
    "入力の Observation だけから検出結果を返す",
    "局面や内部状態を変更しない",
    "確認回数（hysteresis）と信頼度の下限は状態機械が担当し、検出器は単発の判定だけを返す"
  ],
  "補足": [
    "同じ入力なら同じ結果を返す（決定的であること）",
    "反事実 regret の計算は担当しない。呼び出し側が Observation に入れる"
  ]
}
*/
class OpponentMistakeDetector {
  public:
    /*
    {
      "責務": { "~OpponentMistakeDetector": "派生クラスを基底ポインタ経由で安全に破棄する" },
      "副作用": "なし"
    }
    */
    virtual ~OpponentMistakeDetector() = default;

    /*
    {
      "責務": { "name": "検出器の表示名を返す（telemetry と設定の記録に使う）" },
      "戻り値": { "name": "検出器の名前" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] virtual std::string_view name() const noexcept = 0;

    /*
    {
      "責務": { "detect": "1手分の Observation から相手のミスの検出結果を返す" },
      "処理": ["検出条件を判定する", "根拠の信頼度を添えて返す"],
      "引数": { "observation": "検証済みの入力" },
      "戻り値": { "signal": "検出結果" },
      "副作用": "なし",
      "エラー": "派生クラスが定義する"
    }
    */
    [[nodiscard]] virtual MistakeSignal detect(const Observation& observation) const = 0;
};

/*
{
  "責務": { "RegretThresholdDetector": "反事実 regret が閾値以上、または相手が強制負けの域に入ったときに検出する参照検出器" },
  "処理": [
    "相手が強制負けの域にあれば検出する",
    "regret が閾値以上なら検出する",
    "根拠の信頼度は Observation の detector_confidence をそのまま返す"
  ],
  "フィールド": { "regret_threshold_cp": "検出する regret の下限（センチポーン相当。1以上）" },
  "補足": ["学習を要しない決定的な参照実装。学習検出器へ差し替え可能"]
}
*/
class RegretThresholdDetector final : public OpponentMistakeDetector {
  public:
    /*
    {
      "責務": { "RegretThresholdDetector": "検出する regret の下限を設定する" },
      "処理": ["閾値が1以上かを検証する", "閾値を保持する"],
      "引数": { "regret_threshold_cp": "検出する regret の下限（1以上）" },
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "閾値が1未満の時" }
    }
    */
    explicit RegretThresholdDetector(int regret_threshold_cp);

    /*
    {
      "責務": { "name": "検出器の名前を返す" },
      "戻り値": { "name": "regret_threshold_v1" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::string_view name() const noexcept override;

    /*
    {
      "責務": { "detect": "強制負けの域、または regret の閾値超過で検出する" },
      "処理": ["強制負けの域なら検出する", "regret が閾値以上なら検出する", "信頼度を添える"],
      "引数": { "observation": "検証済みの入力" },
      "戻り値": { "signal": "検出結果" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] MistakeSignal detect(const Observation& observation) const override;

  private:
    // 検出する regret の下限（センチポーン相当）
    int regret_threshold_cp_ = 1;
};

/*
{
  "責務": { "SafeConversionProfile": "状態機械の閾値と確認回数をまとめ、決定的な実行条件を表す" },
  "フィールド": {
    "name": "プロファイルの名前（telemetry と記録に使う）",
    "detector_min_confidence": "相手のミスの検出を有効とする信頼度の下限（0以上1以下）",
    "confirm_plies": "昇格に必要な連続手数（1以上）",
    "release_plies": "PRESSURE から SURVIVE へ戻すのに必要な、検出が無い連続手数（1以上）",
    "danger_cap": "危険度の絶対上限（0以上1以下）。超えたら SURVIVE へ戻す",
    "convert_danger_max": "CONVERT を許す危険度の上限（0以上 danger_cap 以下）",
    "convert_advantage_cp": "CONVERT へ入る評価の下限",
    "keep_advantage_cp": "CONVERT を保つ評価の下限（0以上 convert_advantage_cp 以下。入る条件より低くして hysteresis にする）",
    "convert_min_confidence": "勝ち筋の信頼度の下限（0以上1以下）"
  },
  "補足": ["閾値は実測後に定義する。参照プロファイルの値は仮の値（#380）"]
}
*/
struct SafeConversionProfile {
    std::string name;
    double detector_min_confidence = 0.0;
    int confirm_plies = 1;
    int release_plies = 1;
    double danger_cap = 0.0;
    double convert_danger_max = 0.0;
    int convert_advantage_cp = 0;
    int keep_advantage_cp = 0;
    double convert_min_confidence = 0.0;
};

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
[[nodiscard]] SafeConversionProfile reference_profile();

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
void validate_profile(const SafeConversionProfile& profile);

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
void validate_observation(const Observation& observation);

/*
{
  "責務": { "StepRecord": "1手分の状態遷移と判断材料の telemetry を表す" },
  "フィールド": {
    "mode_before": "手の前の状態",
    "mode_after": "手の後の状態",
    "reason": "遷移理由（変わらなければ none）",
    "fallback": "攻撃へ進めなかった、または戻した理由",
    "safety_margin": "danger_cap から危険度を引いた余裕（負なら上限超過）",
    "opponent_regret_cp": "相手のミスの判定に使った regret",
    "detected": "有効なミスの検出があったか（信頼度の下限を満たす）",
    "conversion_confidence": "勝ち筋の信頼度",
    "mistake_streak": "有効な検出が続いた手数",
    "conversion_streak": "勝ち筋の条件が成立し続けた手数",
    "clear_streak": "有効な検出が無かった連続手数",
    "attack_permitted": "この手で攻撃（CONVERT での指し手）を許すか"
  },
  "補足": ["attack_permitted は mode_after が convert の時だけ真。危険度の上限を超えれば必ず偽"]
}
*/
struct StepRecord {
    Mode mode_before = Mode::survive;
    Mode mode_after = Mode::survive;
    TransitionReason reason = TransitionReason::none;
    FallbackReason fallback = FallbackReason::none;
    double safety_margin = 0.0;
    int opponent_regret_cp = 0;
    bool detected = false;
    double conversion_confidence = 0.0;
    int mistake_streak = 0;
    int conversion_streak = 0;
    int clear_streak = 0;
    bool attack_permitted = false;
};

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
[[nodiscard]] std::string to_json(const StepRecord& record);

/*
{
  "責務": { "SafeConversionController": "相手のミスの検出・確認・危険に応じた SURVIVE・PRESSURE・CONVERT の遷移を管理する" },
  "処理": [
    "検出器の結果を信頼度の下限と評価の保持条件で有効な検出にする",
    "有効な検出と勝ち筋の条件を、それぞれ連続手数で数える（hysteresis）",
    "危険度が上限を超えたら攻撃を止め、SURVIVE または PRESSURE へ戻す（即時）",
    "危険度が十分低い時だけ、確認回数に達した昇格を行う"
  ],
  "フィールド": {
    "profile_": "閾値と確認回数",
    "detector_": "相手のミスの検出器（共有で保持し、差し替え可能）",
    "mode_": "現在の状態",
    "mistake_streak_": "有効な検出が続いた手数",
    "conversion_streak_": "勝ち筋の条件が成立し続けた手数",
    "clear_streak_": "有効な検出が無かった連続手数"
  },
  "補足": [
    "昇格は確認回数を要し、降格（危険の上昇）は即時に行う（安全側の非対称）",
    "内部に乱数や時刻を持たないため、同じ入力列には同じ記録列を返す"
  ]
}
*/
class SafeConversionController {
  public:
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
    SafeConversionController(SafeConversionProfile profile, std::shared_ptr<const OpponentMistakeDetector> detector);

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
    StepRecord step(const Observation& observation);

    /*
    {
      "責務": { "mode": "現在の状態を返す" },
      "戻り値": { "mode": "現在の状態" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] Mode mode() const noexcept;

    /*
    {
      "責務": { "reset": "状態と連続手数を初期値に戻す" },
      "処理": ["状態を SURVIVE にする", "連続手数を 0 にする"],
      "副作用": "内部の状態を変更する",
      "エラー": "なし"
    }
    */
    void reset() noexcept;

  private:
    // 閾値と確認回数
    SafeConversionProfile profile_;
    // 相手のミスの検出器
    std::shared_ptr<const OpponentMistakeDetector> detector_;
    // 現在の状態
    Mode mode_ = Mode::survive;
    // 有効な検出が続いた手数
    int mistake_streak_ = 0;
    // 勝ち筋の条件が成立し続けた手数
    int conversion_streak_ = 0;
    // 有効な検出が無かった連続手数
    int clear_streak_ = 0;
};

} // namespace kadoka::safe_conversion
