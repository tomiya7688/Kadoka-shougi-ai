#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::bank {

/*
{
  "責務": { "DebtId": "帳簿内で借金を一意に識別する番号" }
}
*/
using DebtId = std::uint64_t;

/*
{
  "責務": { "DebtType": "借金の種類（損の種類）を表す。v0 は駒損・手損・玉形悪化の3種" }
}
*/
enum class DebtType { Material, Tempo, KingSafety };

/*
{
  "責務": { "RepaymentSource": "返済の源泉（何で返すか）を表す" }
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
  "責務": { "DebtStatus": "借金の状態を表す" },
  "補足": { "Open": "返済中", "Delinquent": "期限超過の未完済", "Default": "返済計画の崩壊", "Closed": "完済" }
}
*/
enum class DebtStatus { Open, Closed, Delinquent, Default };

/*
{
  "責務": { "PlannedRepayment": "返済計画に含まれる1件の予定返済を表す" },
  "フィールド": {
    "source": "返済の源泉",
    "amount": "予定返済額（0以上）",
    "expected_ply": "予定される手数"
  }
}
*/
struct PlannedRepayment {
    RepaymentSource source = RepaymentSource::MaterialRecovery;
    double amount = 0.0;
    int expected_ply = 0;
};

/*
{
  "責務": { "RepaymentPlan": "借金の発行時に決める返済計画を表す。将来イベントの検出は Core 側の未実装の口であり、本計画は入力として受け取る" },
  "フィールド": {
    "expected_events": "予定返済の一覧",
    "confidence": "返済計画の信頼度（0から1）",
    "expected_maturity": "返済期限の手数"
  }
}
*/
struct RepaymentPlan {
    std::vector<PlannedRepayment> expected_events;
    double confidence = 0.0;
    int expected_maturity = 0;
};

/*
{
  "責務": { "DebtEntry": "帳簿に記録された1件の借金を表す。残高は返済済み額と経過手数から再計算する" },
  "フィールド": {
    "id": "借金の番号",
    "type": "借金の種類",
    "principal": "正規化した元本",
    "interest_rate": "1手あたりの利率",
    "issued_ply": "発行した手数",
    "maturity_ply": "返済期限の手数",
    "repaid": "返済済みの合計額",
    "outstanding": "最後に計算した時点の未返済残高",
    "default_risk": "貸倒れ危険（0から1）",
    "status": "借金の状態",
    "plan": "返済計画"
  }
}
*/
struct DebtEntry {
    DebtId id = 0;
    DebtType type = DebtType::Material;
    double principal = 0.0;
    double interest_rate = 0.0;
    int issued_ply = 0;
    int maturity_ply = 0;
    double repaid = 0.0;
    double outstanding = 0.0;
    double default_risk = 0.0;
    DebtStatus status = DebtStatus::Open;
    RepaymentPlan plan;
};

/*
{
  "責務": { "CreditPolicy": "融資の上限と承認の閾値を表す。数値は調整前の既定値であり、実測による調整は #389 で行う" },
  "フィールド": {
    "credit_limit": "未返済残高の合計の上限",
    "max_open_debts": "同時に未完了にできる借金の数の上限（設計書の v0 値）",
    "min_credit": "承認に必要な信用度の下限",
    "max_default_risk": "承認する貸倒れ危険の上限",
    "tolerance_bonus_cap": "借金許容の加点の上限"
  }
}
*/
struct CreditPolicy {
    double credit_limit = 10.0; /* #389 調整前の既定値 */
    std::size_t max_open_debts = 8;
    double min_credit = 0.5;          /* #389 調整前の既定値 */
    double max_default_risk = 0.3;    /* #389 調整前の既定値 */
    double tolerance_bonus_cap = 1.0; /* #389 調整前の既定値 */
};

/*
{
  "責務": { "type_weight": "借金の種類ごとの正規化係数を返す。異なる単位の損を同じ借金単位へ揃える" },
  "引数": { "type": "借金の種類" },
  "戻り値": "正規化係数（0より大きい）",
  "エラー": "なし"
}
*/
double type_weight(DebtType type) noexcept;

/*
{
  "責務": { "interest_rate_for": "借金の種類ごとの1手あたりの利率を返す。玉形の借金は高利、駒損は中利とする" },
  "引数": { "type": "借金の種類" },
  "戻り値": "1手あたりの利率（0以上）",
  "エラー": "なし"
}
*/
double interest_rate_for(DebtType type) noexcept;

/*
{
  "責務": { "normalize_principal": "即時の損を正規化した元本へ変換する" },
  "処理": ["raw_loss が有限かつ0以上か検査する", "種類ごとの係数を掛ける"],
  "引数": { "type": "借金の種類", "raw_loss": "即時の損（0以上）" },
  "戻り値": "正規化した元本",
  "エラー": { "std::invalid_argument": "raw_loss が負または有限でない" }
}
*/
double normalize_principal(DebtType type, double raw_loss);

/*
{
  "責務": { "required_repayment": "元本と利率から、経過手数後に必要な返済額を計算する" },
  "処理": ["引数が範囲内か検査する", "principal * (1 + rate * elapsed_ply) を返す"],
  "引数": { "principal": "元本（0以上）", "rate": "利率（0以上）", "elapsed_ply": "発行からの経過手数（0以上）" },
  "戻り値": "必要な返済額",
  "エラー": { "std::invalid_argument": "引数が範囲外" }
}
*/
double required_repayment(double principal, double rate, int elapsed_ply);

/*
{
  "責務": { "expected_repayment": "返済計画の予定返済額の合計を返す" },
  "引数": { "plan": "返済計画" },
  "戻り値": "予定返済額の合計",
  "エラー": { "std::invalid_argument": "予定返済額が負または有限でない" }
}
*/
double expected_repayment(const RepaymentPlan& plan);

/*
{
  "責務": { "credit_score": "返済計画の信用度を、信頼度・予定返済・必要返済から計算する" },
  "処理": ["required が0より大きいか検査する", "confidence * expected / required を計算し0から1へ丸める"],
  "引数": { "plan": "返済計画", "required": "経過時点での必要返済額（0より大きい）" },
  "戻り値": "信用度（0から1）",
  "エラー": { "std::invalid_argument": "required が0以下" }
}
*/
double credit_score(const RepaymentPlan& plan, double required);

/*
{
  "責務": { "approve_loan": "候補の新規借金を承認するかを判定する" },
  "処理": ["credit が min_credit 以上かつ default_risk が max_default_risk 以下なら承認する"],
  "引数": { "credit": "信用度", "default_risk": "貸倒れ危険", "policy": "融資の閾値" },
  "戻り値": "承認するなら true",
  "エラー": "なし"
}
*/
bool approve_loan(double credit, double default_risk, const CreditPolicy& policy) noexcept;

/*
{
  "責務": { "bank_score": "候補手の銀行評価を、基礎評価に有界な補正を加えて返す" },
  "処理": [
    "loan_profit を 0 から tolerance_bonus_cap の範囲へ丸めて加点する",
    "既存借金の減点と新規貸倒れ危険を引く",
    "返済予定額は基礎評価に二重計上しない"
  ],
  "引数": {
    "base_value": "基礎評価",
    "loan_profit": "融資の期待利益",
    "outstanding_penalty": "既存借金の減点（0以上）",
    "new_default_risk": "新規の貸倒れ危険（0以上）",
    "policy": "融資の閾値"
  },
  "戻り値": "銀行評価",
  "エラー": "なし"
}
*/
double bank_score(double base_value, double loan_profit, double outstanding_penalty, double new_default_risk,
                  const CreditPolicy& policy) noexcept;

/*
{
  "責務": { "DebtLedger": "一局中の未返済借金を帳簿として保持し、返済・期限・状態遷移を決定的に更新する" },
  "処理": [
    "発行は上限を検査してから記録する",
    "返済は発行の古い借金から順に充当する",
    "時刻は単調増加のみ受け付け、利息は経過手数から再計算する"
  ],
  "フィールド": {
    "policy_": "融資の閾値と上限",
    "entries_": "借金の一覧（発行順）",
    "next_id_": "次に発行する番号",
    "as_of_ply_": "残高を計算した時点の手数"
  },
  "副作用": "変更系の関数だけが帳簿を書き換える。候補の試算は帳簿をコピーして行い、本帳簿を変更しない",
  "補足": "Core の盤面遷移からの返済検出、NN による貸倒れ予測は未実装（#389）"
}
*/
class DebtLedger {
  public:
    /*
    {
      "責務": { "DebtLedger": "融資の閾値を指定して空の帳簿を作る" },
      "引数": { "policy": "融資の閾値と上限" },
      "エラー": "なし"
    }
    */
    explicit DebtLedger(CreditPolicy policy = CreditPolicy{});

    /*
    {
      "責務": { "issue": "借金を発行し帳簿へ記録する" },
      "処理": [
        "入力を検査する",
        "残高を発行時点まで更新する",
        "未完了数と未返済残高の合計が上限内なら記録する"
      ],
      "引数": {
        "type": "借金の種類",
        "raw_loss": "即時の損（0より大きい）",
        "issued_ply": "発行手数",
        "plan": "返済計画",
        "default_risk": "貸倒れ危険（0から1）"
      },
      "戻り値": "発行した借金の番号。上限を超える時は nullopt",
      "エラー": { "std::invalid_argument": "入力が範囲外、または発行手数が過去" }
    }
    */
    std::optional<DebtId> issue(DebtType type, double raw_loss, int issued_ply, RepaymentPlan plan,
                                double default_risk);

    /*
    {
      "責務": { "allocate_repayment": "返済の源泉から得た利得を、発行の古い借金から順に充当する" },
      "処理": ["残高を指定手数へ更新する", "未完了の借金へ残高を上限として充当する", "充当後の余りを返す"],
      "引数": { "ply": "現在の手数", "gain": "返済の利得（0以上）" },
      "戻り値": "充当されなかった余り",
      "エラー": { "std::invalid_argument": "gain が負または有限でない、または手数が過去" }
    }
    */
    double allocate_repayment(int ply, double gain);

    /*
    {
      "責務": { "advance_to": "指定手数まで残高と状態を更新する" },
      "処理": ["利息を加えて残高を再計算する", "残高0は Closed にする", "期限到来の未完済は Delinquent にする"],
      "引数": { "ply": "更新先の手数" },
      "エラー": { "std::invalid_argument": "手数が過去" }
    }
    */
    void advance_to(int ply);

    /*
    {
      "責務": { "mark_default": "返済計画の崩壊が確認された借金を Default にする" },
      "引数": { "id": "借金の番号" },
      "エラー": { "std::invalid_argument": "番号が無い、または完済済み" }
    }
    */
    void mark_default(DebtId id);

    /*
    {
      "責務": { "find": "借金番号から帳簿の項目を探す" },
      "引数": { "id": "借金の番号" },
      "戻り値": "見つかった項目。無ければ nullptr",
      "エラー": "なし"
    }
    */
    [[nodiscard]] const DebtEntry* find(DebtId id) const noexcept;

    /*
    {
      "責務": { "entries": "発行順の借金一覧を参照する" },
      "戻り値": "借金の一覧",
      "エラー": "なし"
    }
    */
    [[nodiscard]] const std::vector<DebtEntry>& entries() const noexcept;

    /*
    {
      "責務": { "total_outstanding": "Open と Delinquent の未返済残高の合計を返す" },
      "戻り値": "未返済残高の合計",
      "エラー": "なし"
    }
    */
    [[nodiscard]] double total_outstanding() const noexcept;

    /*
    {
      "責務": { "open_count": "未完了（Open と Delinquent）の借金の数を返す" },
      "戻り値": "未完了の借金の数",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::size_t open_count() const noexcept;

    /*
    {
      "責務": { "policy": "融資の閾値を参照する" },
      "戻り値": "融資の閾値と上限",
      "エラー": "なし"
    }
    */
    [[nodiscard]] const CreditPolicy& policy() const noexcept;

  private:
    /*
    {
      "責務": { "accrue": "全借金の残高と状態を指定手数の時点へ更新する" },
      "引数": { "ply": "更新先の手数" },
      "エラー": { "std::invalid_argument": "手数が過去" }
    }
    */
    void accrue(int ply);

    CreditPolicy policy_;
    std::vector<DebtEntry> entries_;
    DebtId next_id_ = 1;
    int as_of_ply_ = 0;
};

} // namespace kadoka::bank
