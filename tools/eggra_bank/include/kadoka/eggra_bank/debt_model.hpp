#pragma once

// エッグラ銀行（Issue #389）の債務モデルを提供する。債務の種類・状態・返済計画・利息・信用度の純粋な計算だけを持つ。
// 依存: 標準ライブラリのみ（Core・探索・EpisodeState・対局評価には依存しない）

#include <cstdint>
#include <string_view>

namespace kadoka::eggra_bank {

/*
{
  "責務": { "DebtType": "借金の種類（駒損・手損・玉形・空間・機動・構造・主導権）を表す" },
  "補足": ["Issue #389 の DebtType に従う。利率は default_interest_rate で決める"]
}
*/
enum class DebtType { Material, Tempo, KingSafety, Space, Mobility, Structure, Initiative };

/*
{
  "責務": { "DebtStatus": "債務の状態（未返済・期限超過・完済・債務不履行）を表す" },
  "補足": ["Open は満期前の未返済、Delinquent は満期から猶予内の未返済、Default は猶予を超えた未返済または明示された破綻"]
}
*/
enum class DebtStatus { Open, Delinquent, Closed, Default };

/*
{
  "責務": { "RepaymentSource": "返済源（駒の回収・成り・玉への攻め・突破・主導権の転換・強制手順）を表す" },
  "補足": ["Issue #389 の v0 source に従う"]
}
*/
enum class RepaymentSource {
    MaterialRecovery,
    PromotionGain,
    KingAttackGain,
    BreakthroughGain,
    InitiativeConversion,
    ForcedSequenceGain
};

/*
{
  "責務": { "DebtId": "帳簿の中で債務を一意に指す識別子（1から始まる連番）" },
  "補足": ["0 は未発行を表す"]
}
*/
using DebtId = std::uint64_t;

/*
{
  "責務": { "RepaymentPlan": "債務を発行する時点で決めた返済計画（返済源・見込み返済額・満期・回収の確信度）を保持する" },
  "フィールド": {
    "source": "返済源",
    "expected_repayment": "満期までに見込む返済額（単位は正規化された債務単位）",
    "expected_maturity": "返済期限の手数（発行手数より大きいこと）",
    "confidence": "返済計画の確信度（0 以上 1 以下）"
  },
  "補足": ["返済予定額は BaseValue と二重計上しない。返済予定は与信の根拠としてだけ使う（Issue #389）"]
}
*/
struct RepaymentPlan {
    RepaymentSource source = RepaymentSource::MaterialRecovery;
    double expected_repayment = 0.0;
    int expected_maturity = 0;
    double confidence = 0.0;
};

/*
{
  "責務": { "default_interest_rate": "債務の種類ごとの利率（1手あたりの単利）を返す" },
  "処理": ["種類ごとの既定値を返す"],
  "引数": { "type": "債務の種類" },
  "戻り値": { "rate": "利率（0 より大きく 1 より小さい）" },
  "副作用": {},
  "エラー": { "invalid_argument": "未知の債務の種類" },
  "補足": [
    "Material 0.08、Tempo 0.12、KingSafety 0.25 は Issue #389 の帳簿例の値（#389）",
    "Space は Issue #389 の「低」の既定値 0.05（#389）",
    "Mobility・Structure・Initiative は未確定のため中間値 0.10（#389）"
  ]
}
*/
double default_interest_rate(DebtType type);

/*
{
  "責務": { "is_repayment_source_for": "返済源が債務の種類の返済に使えるかを判定する（RepaymentDetector の対応表）" },
  "処理": [
    "Material は MaterialRecovery を返済源とする（駒の回収）",
    "Tempo は InitiativeConversion と ForcedSequenceGain を返済源とする（主導権の回復・強制手順）",
    "KingSafety は KingAttackGain を返済源とする（玉への攻め）",
    "Space は BreakthroughGain（突破）、Mobility は PromotionGain（成り）、Structure は ForcedSequenceGain（強制手順）、Initiative は InitiativeConversion（主導権の転換）を返済源とする（仮、#389）"
  ],
  "引数": {
    "type": "債務の種類",
    "source": "返済源"
  },
  "戻り値": { "matches": "返済に使えるなら真" },
  "副作用": {},
  "エラー": { "invalid_argument": "未知の債務の種類または返済源" },
  "補足": [
    "Space・Mobility・Structure・Initiative の対応は仕様不足のための既定値であり、対局評価で見直す（仮、#389）。判断の理由と退けた案は EGGRA_BANK_V0.md の判断記録",
    "KingSafety の「玉囲いの回復」は返済源に無いため未対応（Issue #389）"
  ]
}
*/
bool is_repayment_source_for(DebtType type, RepaymentSource source);

/*
{
  "責務": { "to_string(DebtType)": "債務の種類の名前を返す（telemetry 用）" },
  "引数": { "type": "債務の種類" },
  "戻り値": { "name": "種類の英語名" },
  "副作用": {},
  "エラー": { "invalid_argument": "未知の債務の種類" }
}
*/
std::string_view to_string(DebtType type);

/*
{
  "責務": { "to_string(DebtStatus)": "債務の状態の名前を返す（telemetry 用）" },
  "引数": { "status": "債務の状態" },
  "戻り値": { "name": "状態の英語名" },
  "副作用": {},
  "エラー": { "invalid_argument": "未知の債務の状態" }
}
*/
std::string_view to_string(DebtStatus status);

/*
{
  "責務": { "required_repayment": "ある手数時点で必要な返済額 Principal * (1 + InterestRate * elapsed) を計算する" },
  "処理": [
    "元本と利率を検証する",
    "経過手数 elapsed を発行手数から求める（発行前は 0）",
    "単利の式で必要返済額を返す"
  ],
  "引数": {
    "principal": "元本（正の有限値）",
    "interest_rate": "1手あたりの利率（0 以上の有限値）",
    "issued_ply": "発行した手数（0 以上）",
    "ply": "評価する手数"
  },
  "戻り値": { "required": "その手数で必要な返済額（元本以上）" },
  "副作用": {},
  "エラー": { "invalid_argument": "元本・利率・手数のいずれかが範囲外" },
  "補足": ["利息は元本に対する単利。返済済み額は呼び出し側が差し引く"]
}
*/
double required_repayment(double principal, double interest_rate, int issued_ply, int ply);

/*
{
  "責務": { "validate_plan": "返済計画の値が範囲内かを検査する" },
  "処理": [
    "見込み返済額が 0 以上の有限値かを確かめる",
    "確信度が 0 以上 1 以下かを確かめる",
    "満期が発行手数より後かを確かめる"
  ],
  "引数": {
    "plan": "検査する返済計画",
    "issued_ply": "発行した手数"
  },
  "戻り値": {},
  "副作用": {},
  "エラー": { "invalid_argument": "いずれかの値が範囲外" }
}
*/
void validate_plan(const RepaymentPlan& plan, int issued_ply);

/*
{
  "責務": { "default_risk_from_confidence": "確信度から債務不履行の危険度を求める" },
  "処理": ["確信度を検査する", "1 から確信度を引いた値を返す"],
  "引数": { "confidence": "返済計画の確信度（0 以上 1 以下）" },
  "戻り値": { "risk": "債務不履行の危険度（0 以上 1 以下）" },
  "副作用": {},
  "エラー": { "invalid_argument": "確信度が 0 以上 1 以下でない、または有限でない" }
}
*/
double default_risk_from_confidence(double confidence);

/*
{
  "責務": { "credit_score": "返済計画の返済能力を CreditScore = 確信度 * 見込み返済額 / 必要返済額 で求める" },
  "処理": [
    "必要返済額が正の有限値かを確かめる",
    "返済計画の確信度と見込み返済額を使って比を求める"
  ],
  "引数": {
    "plan": "評価する返済計画",
    "required": "満期時点で必要な返済額（正の有限値）"
  },
  "戻り値": { "score": "返済能力（0 以上）" },
  "副作用": {},
  "エラー": { "invalid_argument": "必要返済額が正の有限値でない、または返済計画の値が範囲外" },
  "補足": ["search stability・相手の抵抗・評価器の一致などは探索との接続後に加える（未実装。依存: 探索の SearchEvidence）"]
}
*/
double credit_score(const RepaymentPlan& plan, double required);

} // namespace kadoka::eggra_bank
