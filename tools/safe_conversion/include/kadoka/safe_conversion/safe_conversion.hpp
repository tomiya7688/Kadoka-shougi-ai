#pragma once

/*
かたいやつの Safe Conversion（SURVIVE・PRESSURE・CONVERT の3モード）の純粋部分を提供する（#380）。
相手のミスの検出 I/F と着手評価からの根拠の純粋な作成、確認期間（hysteresis）つきの遷移、危険増加時の1段階ロールバック、
1手分の telemetry を、入力値を受け取る純粋関数として持つ。
依存: 標準ライブラリのみ。
未実装（依存: 独立再探索の結果、#297 の PunishmentEvent、Core の局面、対局評価）: 相手のミスの実測、局面からの入力作成、公式AIへの組み込み。
*/

#include <cstddef>
#include <limits>
#include <string>
#include <vector>

namespace kadoka::safe_conversion {

// telemetry の保存形式の版の名前（1行目の schema に入る）
inline constexpr const char* kSafeConversionTelemetrySchema = "safe_conversion_telemetry_v1";

// 相手のミスの強さ（0から1）を正規化する基準のセンチポーン。score_fusion_adapter の kBaseScaleCp と同じ 1000 cp の桁に合わせる（#380）
inline constexpr double kMistakeScaleCp = 1000.0;

/*
{
  "責務": { "Mode": "かたいやつの勝ち切りの状態（SURVIVE・PRESSURE・CONVERT）を表す" },
  "補足": ["状態名は実装時に変更可（Issue #380）。CONVERT から PRESSURE、PRESSURE から SURVIVE への1段階ロールバックを持つ"]
}
*/
enum class Mode { Survive, Pressure, Convert };

/*
{
  "責務": { "TransitionReason": "モードが変わった、または変わらなかった理由を表す" },
  "補足": [
    "Hold は、確認期間の途中またはモードを変えない場合",
    "DangerRollback は、致命的な危険が許容上限を超えたための1段階のロールバック"
  ]
}
*/
enum class TransitionReason {
    Hold,
    MistakeConfirmed,
    MistakeLost,
    ConversionConfirmed,
    ConversionLost,
    DangerRollback,
};

/*
{
  "責務": { "FallbackReason": "攻めを続けず安全側へ戻した理由を表す" },
  "補足": ["None は戻していない場合。DangerRise は危険の増加、ConversionLost は安全な勝ち筋の喪失によるもの"]
}
*/
enum class FallbackReason { None, DangerRise, ConversionLost };

/*
{
  "責務": { "mode_name": "モードの機械名（telemetry に入る文字列）を返す" },
  "処理": ["モードを対応する英小文字の名前へ変える"],
  "引数": { "mode": "名前を得たいモード" },
  "戻り値": { "name": "survive・pressure・convert のいずれか" },
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
[[nodiscard]] const char* mode_name(Mode mode);

/*
{
  "責務": { "MistakeEvidence": "相手の1手について、外部の評価器・再探索から得た悪化の根拠を表す" },
  "フィールド": {
    "regret_cp": "相手着手の counterfactual regret（センチポーン、0以上、有限）",
    "tactical_drop_cp": "駒得と玉の安全度の悪化量のうち大きい方（センチポーン、0以上、有限）",
    "forced_loss_entered": "強制負けの圏へ入ったか",
    "confidence": "複数の評価器の一致の信頼度（0以上1以下）"
  },
  "副作用": {},
  "エラー": {},
  "補足": ["値の出所は独立再探索と複数評価器で、本モジュールは計算しない"]
}
*/
struct MistakeEvidence {
    double regret_cp = 0.0;
    double tactical_drop_cp = 0.0;
    bool forced_loss_entered = false;
    double confidence = 1.0;
};

/*
{
  "責務": { "MistakeSignal": "相手のミスの強さ（0から1）と、強制負けの圏へ入ったかを表す" },
  "フィールド": {
    "strength": "ミスの強さ（0以上1以下）。0.1 は 100 cp（kMistakeScaleCp の 1 割）に相当する（#380）",
    "forced_loss": "強制負けの圏へ入ったか"
  },
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
struct MistakeSignal {
    double strength = 0.0;
    bool forced_loss = false;
};

/*
{
  "責務": { "OpponentMistakeDetector": "相手のミスの検出 I/F。探索・評価器の実装に依らず、根拠からミスの信号を返す" },
  "処理": ["根拠を受け取り、ミスの信号へ変換する"],
  "引数": { "evidence": "相手の1手の悪化の根拠" },
  "戻り値": { "signal": "ミスの強さと強制負けの圏の有無" },
  "副作用": {},
  "エラー": { "invalid_argument": "根拠の値が有限でない、または範囲外（派生クラスの責任）" },
  "補足": ["Core や対局評価へ接続する検出器は、この I/F を実装して差し替える"]
}
*/
class OpponentMistakeDetector {
  public:
    virtual ~OpponentMistakeDetector() = default;

    // 根拠からミスの信号を求める（派生クラスが実装する）
    [[nodiscard]] virtual MistakeSignal detect(const MistakeEvidence& evidence) const = 0;
};

/*
{
  "責務": { "ScaledMistakeDetector": "regret と悪化量を kMistakeScaleCp で正規化し、信頼度を掛けてミスの強さにする既定の検出器" },
  "処理": [
    "根拠の値域を検査する",
    "強制負けの圏へ入った場合は強さを 1 とする",
    "regret と悪化量の大きい方を kMistakeScaleCp で割り、1 で頭打ちにする",
    "信頼度を掛ける"
  ],
  "フィールド": {},
  "副作用": {},
  "エラー": { "invalid_argument": "regret_cp・tactical_drop_cp が有限でない、または負、confidence が 0 から 1 の範囲外" },
  "補足": []
}
*/
class ScaledMistakeDetector final : public OpponentMistakeDetector {
  public:
    // 既定の検出器を作る
    ScaledMistakeDetector() = default;

    /*
    {
      "責務": { "detect": "根拠からミスの信号を求める" },
      "処理": ["根拠を検査する", "強制負けの圏なら強さ 1 を返す", "正規化して信頼度を掛けた強さを返す"],
      "引数": { "evidence": "相手の1手の悪化の根拠" },
      "戻り値": { "signal": "ミスの強さ（0以上1以下）と強制負けの圏の有無" },
      "副作用": {},
      "エラー": { "invalid_argument": "根拠の値が有効範囲外" },
      "補足": []
    }
    */
    [[nodiscard]] MistakeSignal detect(const MistakeEvidence& evidence) const override;
};

/*
{
  "責務": { "MoveEvaluationInput": "相手の1手について、呼び出し側が求めた評価値と駒得・玉の安全度から、ミスの根拠を作るための入力を表す" },
  "フィールド": {
    "best_cp": "その局面の最善手の評価（相手の手番からの cp、有限）",
    "played_cp": "相手が実際に指した手の評価（相手の手番からの cp、有限）",
    "material_before_cp": "着手前の駒得（cp、有限）",
    "material_after_cp": "着手後の駒得（cp、有限）",
    "king_safety_before_cp": "着手前の玉の安全度（cp、有限、大きいほど安全）",
    "king_safety_after_cp": "着手後の玉の安全度（cp、有限、大きいほど安全）",
    "forced_loss_entered": "着手後に強制負けの圏へ入ったか",
    "confidence": "複数の評価器の一致の信頼度（0以上1以下）。算出式は仕様不足のため呼び出し側が与える"
  },
  "副作用": {},
  "エラー": { "invalid_argument": "cp 値が有限でない、または confidence が 0 から 1 の範囲外" },
  "補足": ["regret は best_cp と played_cp の差の負でない部分、駒得・玉の安全度の悪化量は着手前後の減少分の負でない部分とする（#380 の候補 signal の定義）。独立再探索の値そのものは本入力に含まない"]
}
*/
struct MoveEvaluationInput {
    double best_cp = 0.0;
    double played_cp = 0.0;
    double material_before_cp = 0.0;
    double material_after_cp = 0.0;
    double king_safety_before_cp = 0.0;
    double king_safety_after_cp = 0.0;
    bool forced_loss_entered = false;
    double confidence = 1.0;
};

/*
{
  "責務": { "build_mistake_evidence": "相手の1手の評価値・駒得・玉の安全度から、ミスの根拠（MistakeEvidence）を純粋に作る" },
  "処理": [
    "cp 値が有限か、信頼度が 0 から 1 の範囲かを検査する",
    "regret を max(0, best_cp - played_cp) とする",
    "駒得と玉の安全度の悪化量を、着手前後の減少分の max(0, before - after) とする",
    "悪化量は両者の大きい方とする"
  ],
  "引数": { "input": "着手の評価値・駒得・玉の安全度・信頼度" },
  "戻り値": { "evidence": "regret・悪化量・強制負けの圏・信頼度を持つ根拠" },
  "副作用": {},
  "エラー": { "invalid_argument": "cp 値が有限でない、または confidence が範囲外" },
  "補足": ["純粋関数。同じ入力には必ず同じ根拠を返す（deterministic profile）"]
}
*/
[[nodiscard]] MistakeEvidence build_mistake_evidence(const MoveEvaluationInput& input);

/*
{
  "責務": { "EvaluatorVerdict": "1つの評価器が与えた着手後の評価値と信頼度を表す。複数評価器の一致を見るための入力（#380 の候補 signal）" },
  "フィールド": {
    "score_cp": "評価器の着手後の評価値（cp。有限値）",
    "confidence": "評価器の信頼度（0以上1以下）"
  },
  "副作用": {},
  "エラー": {},
  "補足": ["値の出所は評価器の実装側。本モジュールは評価器を呼ばない"]
}
*/
struct EvaluatorVerdict {
    double score_cp = 0.0;
    double confidence = 1.0;
};

/*
{
  "責務": { "AgreementConfig": "評価器間の不一致を高信頼の不一致と数えるための既定の閾値" },
  "フィールド": {
    "min_confidence": "不一致と数えるために全評価器が満たす信頼度の下限（0以上1以下）。既定 0.6 は #380 の仮の採用値で、実測後に定める",
    "disagreement_spread_cp": "不一致と数える評価値の開き（cp。0以上）。既定 100 cp は kMistakeScaleCp の 1 割で mistake_enter と同じ桁（#380）"
  },
  "副作用": {},
  "エラー": {},
  "補足": ["数値は仕様不足のための既定値（#380）。理由と退けた案は SAFE_CONVERSION_V1 に書く"]
}
*/
struct AgreementConfig {
    double min_confidence = 0.6;
    double disagreement_spread_cp = 100.0;
};

/*
{
  "責務": { "EvaluatorAgreement": "複数評価器の着手評価の一致の結果（開き・一致の信頼度・高信頼の不一致の有無）を表す" },
  "フィールド": {
    "spread_cp": "評価値の最大と最小の差（cp。0以上）",
    "confidence": "一致の信頼度（0以上1以下）。最低の評価器信頼度に、開きの割合（1 で頭打ち）を掛けた値。ミスの根拠の confidence へ渡せる",
    "high_confidence_disagreement": "全評価器の信頼度が下限以上で、開きが閾値以上の時に真"
  },
  "副作用": {},
  "エラー": {},
  "補足": ["解消の状態遷移は本関数の外（呼び出し側）の責任とする"]
}
*/
struct EvaluatorAgreement {
    double spread_cp = 0.0;
    double confidence = 0.0;
    bool high_confidence_disagreement = false;
};

/*
{
  "責務": { "assess_evaluator_agreement": "複数評価器の着手評価の一致を純粋に評価し、高信頼の不一致を判定する（#380 の既定式）" },
  "処理": [
    "評価器が2つ以上あるか、評価値が有限か、信頼度と閾値が範囲内かを検査する",
    "開きを最大値と最小値の差とする",
    "一致の信頼度を、最低の評価器信頼度 × (1 - min(1, 開き / kMistakeScaleCp)) とする",
    "全評価器の信頼度が下限以上、かつ開きが 0 より大きく閾値以上の時に高信頼の不一致とする"
  ],
  "引数": {
    "verdicts": "評価器ごとの評価値と信頼度（2件以上）",
    "config": "不一致の閾値（既定値は AgreementConfig）"
  },
  "戻り値": { "agreement": "開き・一致の信頼度・高信頼の不一致の有無" },
  "副作用": {},
  "エラー": { "invalid_argument": "評価器が2件未満、評価値が有限でない、信頼度や閾値が範囲外" },
  "補足": ["純粋関数。同じ入力には必ず同じ結果を返す（deterministic profile）"]
}
*/
[[nodiscard]] EvaluatorAgreement assess_evaluator_agreement(const std::vector<EvaluatorVerdict>& verdicts,
                                                            const AgreementConfig& config = {});

/*
{
  "責務": { "ConversionConfig": "遷移の閾値と確認期間を設定する" },
  "フィールド": {
    "mistake_enter": "この強さ以上の手を、ミスの確認期間に数える（0より大きく1以下）。既定 0.1 は #380 の桁合わせ",
    "mistake_exit": "この強さ未満の手で、ミスの確認期間を解消する（0以上、mistake_enter 以下）。既定 0.05 は #380 の桁合わせ",
    "pressure_confirm_plies": "PRESSURE への移行、および SURVIVE への復帰に必要な連続手数（1以上）。既定 4 は kForecastHorizonPlies（#380 の桁合わせ）",
    "convert_confirm_plies": "CONVERT への移行に必要な連続手数（1以上）。既定 4 は #380 の桁合わせ",
    "danger_cap": "致命的な危険の許容上限（0以上1以下）。超えると攻めを続けない。既定 0.05 は確率の桁の採用値（#380、実測後に定める）",
    "win_lower_bound_min": "勝ち筋の信頼下限の最小値（0以上1以下）。既定 0.9 は #380 の採用値（実測後に定める）",
    "min_advantage_plies": "有利が維持された最小手数。既定 4 は #380 の「数ply維持」の桁合わせ",
    "forced_loss_probability_min": "相手の強制負け確率の下限値の最小値（0以上1以下）。既定 0.95 は仮の採用値（#380、実測後に定める）"
  },
  "副作用": {},
  "エラー": { "invalid_argument": "閾値の範囲外、または連続手数が 0" },
  "補足": ["数値は既存の類似実装の桁に合わせた採用値で、実測後に見直す（#380）"]
}
*/
struct ConversionConfig {
    double mistake_enter = 0.1;
    double mistake_exit = 0.05;
    std::size_t pressure_confirm_plies = 4;
    std::size_t convert_confirm_plies = 4;
    double danger_cap = 0.05;
    double win_lower_bound_min = 0.9;
    std::size_t min_advantage_plies = 4;
    double forced_loss_probability_min = 0.95;
};

/*
{
  "責務": { "ConversionState": "遷移をまたいで保持する状態（モード・手数・確認期間の連続数）を表す" },
  "フィールド": {
    "mode": "現在のモード",
    "ply": "処理済みの手数",
    "mistake_streak": "ミスの強さが mistake_enter 以上の連続手数（SURVIVE で使う）",
    "calm_streak": "ミスの強さが mistake_exit 未満の連続手数（PRESSURE から戻る判定に使う）",
    "convert_streak": "勝ち筋の安全条件を満たす連続手数（PRESSURE で使う）"
  },
  "副作用": {},
  "エラー": {},
  "補足": ["初期状態は SURVIVE で、全ての連続数は 0"]
}
*/
struct ConversionState {
    Mode mode = Mode::Survive;
    std::size_t ply = 0;
    std::size_t mistake_streak = 0;
    std::size_t calm_streak = 0;
    std::size_t convert_streak = 0;
};

/*
{
  "責務": { "ConversionInput": "1手分の遷移の入力（ミスの信号・危険・勝ち筋・有利の手数・相手の強制負け確率）を表す" },
  "フィールド": {
    "mistake": "相手の手のミスの信号",
    "catastrophic_risk": "致命的な危険の度合い（0以上1以下）",
    "win_lower_bound": "手番側の勝ち筋の信頼下限（0以上1以下）",
    "forced_win": "詰みなどの強制勝ちが確立しているか",
    "advantage_plies": "有利が維持された手数",
    "opponent_forced_loss_probability": "相手が強制負けになる確率の下限値（0以上1以下）。推定がなければ 0"
  },
  "副作用": {},
  "エラー": { "invalid_argument": "危険・勝ち筋・ミスの強さが有効範囲外" },
  "補足": []
}
*/
struct ConversionInput {
    MistakeSignal mistake{};
    double catastrophic_risk = 0.0;
    double win_lower_bound = 0.0;
    bool forced_win = false;
    std::size_t advantage_plies = 0;
    double opponent_forced_loss_probability = 0.0;
};

/*
{
  "責務": { "SafeConversionTelemetry": "1手分の判断記録（モード・理由・安全余裕・検出した後悔・変換の信頼度）を表す" },
  "フィールド": {
    "ply": "処理した手数",
    "mode_before": "遷移前のモード",
    "mode_after": "遷移後のモード",
    "reason": "遷移の理由",
    "fallback": "安全側へ戻した理由",
    "safety_margin": "危険の許容上限から現在の危険を引いた値（負なら超過）",
    "detected_regret": "検出したミスの強さ",
    "conversion_confidence": "勝ち筋の信頼度（強制勝ちなら 1、それ以外は勝ち筋の信頼下限と相手の強制負け確率の大きい方）"
  },
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
struct SafeConversionTelemetry {
    std::size_t ply = 0;
    Mode mode_before = Mode::Survive;
    Mode mode_after = Mode::Survive;
    TransitionReason reason = TransitionReason::Hold;
    FallbackReason fallback = FallbackReason::None;
    double safety_margin = 0.0;
    double detected_regret = 0.0;
    double conversion_confidence = 0.0;
};

/*
{
  "責務": { "ConversionStep": "1手の遷移の結果（次の状態と判断記録）を保持する" },
  "フィールド": {
    "next": "次の手の開始時点の状態",
    "telemetry": "今回の手の判断記録"
  },
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
struct ConversionStep {
    ConversionState next{};
    SafeConversionTelemetry telemetry{};
};

/*
{
  "責務": { "default_conversion_config": "既定の閾値を返す。同じ入力から同じ結果になる deterministic profile の基準となる" },
  "処理": ["ConversionConfig の既定値を返す"],
  "引数": {},
  "戻り値": { "config": "既定の閾値と確認期間" },
  "副作用": {},
  "エラー": {},
  "補足": ["閾値の採用理由は設計書（doc/ai/SAFE_CONVERSION_V1.md）に記録する"]
}
*/
[[nodiscard]] ConversionConfig default_conversion_config();

/*
{
  "責務": { "is_safe_conversion": "1手の入力が安全な勝ち筋の条件を満たすかを判定する" },
  "処理": [
    "危険が許容上限以下かを見る",
    "強制勝ちなら満たすと判定する",
    "有利の手数が閾値以上で、勝ち筋の信頼下限か相手の強制負け確率のどちらかが閾値以上かを見る"
  ],
  "引数": {
    "input": "1手分の入力",
    "config": "閾値"
  },
  "戻り値": { "ok": "安全な勝ち筋の条件を満たすなら true" },
  "副作用": {},
  "エラー": {},
  "補足": ["入力の値域の検査は step で行う"]
}
*/
[[nodiscard]] bool is_safe_conversion(const ConversionInput& input, const ConversionConfig& config);

/*
{
  "責務": { "step": "1手分の入力から、次のモードと判断記録を求める" },
  "処理": [
    "閾値と入力の値域を検査する",
    "危険が許容上限を超えたら、CONVERT は PRESSURE へ、PRESSURE は SURVIVE へ1段階戻す",
    "SURVIVE では、ミスの確認期間が満ちたら PRESSURE へ移る",
    "PRESSURE では、安全な勝ち筋の確認期間が満ちたら CONVERT へ、ミスが解消された期間が満ちたら SURVIVE へ戻る",
    "CONVERT では、安全な勝ち筋の条件が崩れたら PRESSURE へ戻す",
    "判断記録を作る"
  ],
  "引数": {
    "state": "遷移前の状態",
    "input": "1手分の入力",
    "config": "閾値と確認期間"
  },
  "戻り値": { "result": "次の状態と判断記録" },
  "副作用": {},
  "エラー": { "invalid_argument": "閾値または入力の値が有効範囲外" },
  "補足": ["SURVIVE から CONVERT へ直接は移らない", "確認期間の途中で一時的に閾値を割った手は、連続数を解消するが、閾値の帯の中では連続数を保つ"]
}
*/
[[nodiscard]] ConversionStep step(const ConversionState& state, const ConversionInput& input,
                                  const ConversionConfig& config);

/*
{
  "責務": { "update_advantage_plies": "有利が大きいまま続いた手数を数える（#380 の「advantageが数ply維持される」）" },
  "処理": ["評価値が閾値以上なら直前の手数に1を足し、未満なら0に戻す"],
  "引数": {
    "previous_plies": "直前までの連続手数",
    "advantage_cp": "手番側の有利（cp、有限）",
    "large_advantage_cp": "大きな有利と数える下限（cp、0より大きい有限値）。既定 300 cp は仮の採用値（#380、実測後に定める）"
  },
  "戻り値": { "plies": "ConversionInput::advantage_plies へ渡す連続手数" },
  "副作用": {},
  "エラー": { "invalid_argument": "有利が有限でない、または閾値が 0 以下か有限でない" },
  "補足": ["純粋関数"]
}
*/
[[nodiscard]] std::size_t update_advantage_plies(std::size_t previous_plies, double advantage_cp,
                                                 double large_advantage_cp = 300.0);

/*
{
  "責務": { "OutcomeBoundConfig": "勝率の標本から下限と危険を求める時の閾値を設定する" },
  "フィールド": {
    "tail_alpha": "下限に使う下側の割合（0より大きく1以下）。既定 0.2 は kReferenceCvarAlpha と同じ値",
    "catastrophic_win_probability": "この勝率以下の標本を致命的と数える（0以上1以下）。既定 0.1 は仮の採用値（#380、実測後に定める）"
  },
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
struct OutcomeBoundConfig {
    double tail_alpha = 0.2;
    double catastrophic_win_probability = 0.1;
};

/*
{
  "責務": { "OutcomeBounds": "勝率の標本から求めた勝ち筋の下限と致命的な危険を表す" },
  "フィールド": {
    "win_lower_bound": "下側の割合に入る標本の平均（0以上1以下）",
    "catastrophic_risk": "致命的な標本の割合（0以上1以下）"
  },
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
struct OutcomeBounds {
    double win_lower_bound = 0.0;
    double catastrophic_risk = 1.0;
};

/*
{
  "責務": { "estimate_outcome_bounds": "1つの着手後の勝率の標本から、下限（CVaR）と致命的な危険を求める" },
  "処理": [
    "閾値と標本の値域を検査する",
    "標本を昇順に並べ、下から ceil(tail_alpha * 件数) 件の平均を下限とする",
    "致命的な閾値以下の標本の割合を危険とする"
  ],
  "引数": {
    "win_samples": "評価器や読み筋ごとの手番側の勝率（0以上1以下、1件以上）。順序は結果に影響しない",
    "config": "閾値"
  },
  "戻り値": { "bounds": "勝ち筋の下限と致命的な危険" },
  "副作用": {},
  "エラー": { "invalid_argument": "標本が空、標本や閾値が範囲外" },
  "補足": ["標本の生成（評価器・探索）は呼び出し側の責任とする"]
}
*/
[[nodiscard]] OutcomeBounds estimate_outcome_bounds(std::vector<double> win_samples,
                                                    const OutcomeBoundConfig& config = {});

/*
{
  "責務": { "MoveCandidate": "モード別の着手選択に使う1つの候補手の値を表す" },
  "フィールド": {
    "move_id": "候補手の識別子（空でなく、候補内で重複しない）",
    "catastrophic_risk": "致命的な危険（0以上1以下）",
    "win_lower_bound": "勝ち筋の信頼下限（0以上1以下）",
    "forced_win": "この手で強制勝ちが確立するか",
    "win_distance_plies": "勝ちまでの手数の見積り（小さいほど短い）。不明なら最大値",
    "opponent_safe_replies": "相手に残る安全な応手の数。不明なら最大値"
  },
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
struct MoveCandidate {
    std::string move_id;
    double catastrophic_risk = 1.0;
    double win_lower_bound = 0.0;
    bool forced_win = false;
    std::size_t win_distance_plies = std::numeric_limits<std::size_t>::max();
    std::size_t opponent_safe_replies = std::numeric_limits<std::size_t>::max();
};

/*
{
  "責務": { "SelectionConfig": "モード別の着手選択で同等と見なす幅を設定する" },
  "フィールド": {
    "retention_tolerance": "PRESSURE で有利を保ったと見なす下限の低下幅（0以上1以下）。既定 0.02 は仮の採用値（#380）",
    "risk_tolerance": "CONVERT で安全性が同等と見なす危険の差（0以上1以下）。既定 0.01 は仮の採用値（#380）"
  },
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
struct SelectionConfig {
    double retention_tolerance = 0.02;
    double risk_tolerance = 0.01;
};

/*
{
  "責務": { "MoveSelection": "選んだ候補と、許容上限内の候補がなかったかを表す" },
  "フィールド": {
    "index": "入力の候補列での添字",
    "least_bad": "全候補が危険の許容上限を超え、危険が最小の手を選んだ場合に true"
  },
  "副作用": {},
  "エラー": {},
  "補足": []
}
*/
struct MoveSelection {
    std::size_t index = 0;
    bool least_bad = false;
};

/*
{
  "責務": { "select_move": "現在のモードの方針で候補手を1つ選ぶ。全モードで危険の許容上限を超える手を避ける" },
  "処理": [
    "閾値と候補の値域、識別子の重複を検査する",
    "許容上限内の候補がなければ、危険が最小、次に下限が最大の手を選ぶ",
    "SURVIVE は危険の小さい順、下限の大きい順、相手の安全な応手の少ない順に選ぶ",
    "PRESSURE は下限が最大の手を基準にし、基準より危険が増えず下限が許容幅内の手から、相手の安全な応手が少ない手を選ぶ",
    "CONVERT は危険が最小値から許容幅内の手に絞り、強制勝ち（短い順）、次に下限の大きい順、短い順に選ぶ",
    "残る同順位は識別子の昇順で決める"
  ],
  "引数": {
    "mode": "現在のモード",
    "candidates": "候補手（1件以上）",
    "config": "遷移と共通の閾値（danger_cap を使う）",
    "selection": "同等と見なす幅"
  },
  "戻り値": { "selection": "選んだ添字と least_bad" },
  "副作用": {},
  "エラー": { "invalid_argument": "候補が空、値や閾値が範囲外、識別子が空か重複" },
  "補足": ["候補の並び順に依らず同じ手を選ぶ（deterministic profile）"]
}
*/
[[nodiscard]] MoveSelection select_move(Mode mode, const std::vector<MoveCandidate>& candidates,
                                        const ConversionConfig& config, const SelectionConfig& selection = {});

/*
{
  "責務": { "telemetry_to_json_line": "判断記録を1行の JSON 文字列（改行なし）にする" },
  "処理": [
    "schema・手数・モードと理由を並べる",
    "数値を固定の精度で書く"
  ],
  "引数": { "record": "判断記録" },
  "戻り値": { "line": "1行の JSON 文字列（末尾に改行を含まない）" },
  "副作用": {},
  "エラー": { "invalid_argument": "数値が有限でない" },
  "補足": ["同じ記録から同じ文字列になる"]
}
*/
[[nodiscard]] std::string telemetry_to_json_line(const SafeConversionTelemetry& record);

} // namespace kadoka::safe_conversion
