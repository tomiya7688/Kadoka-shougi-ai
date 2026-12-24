#pragma once

// エッグラ銀行（Issue #389）の債務イベントの記録 DebtTelemetry を提供する。発行・返済・期限超過・完済・破綻を決定的な順序で残す。
// 依存: kadoka_shogi_eggra_bank（debt_ledger）。標準ライブラリのみ。Refinanced と DebtSpiral は対局の履歴が必要なため後続単位。

#include "kadoka/eggra_bank/debt_ledger.hpp"

#include <cstddef>
#include <map>
#include <string_view>
#include <vector>

namespace kadoka::eggra_bank {

/*
{
  "責務": { "DebtEventKind": "帳簿で起きた債務イベントの種類を表す（Issue #389 の events の一部）" },
  "値": {
    "LoanIssued": "LOAN_ISSUED。債務が発行された",
    "Payment": "PAYMENT。返済額が1件の債務へ配分された",
    "FullyRepaid": "FULLY_REPAID。残高が0になり完済した",
    "Delinquent": "DELINQUENT。満期を過ぎて期限超過になった",
    "Default": "DEFAULT。債務不履行（破綻の明示、または猶予の超過）になった"
  },
  "補足": ["REFINANCED と DEBT_SPIRAL は対局の履歴（返済の由来・旧債務）が必要なため未実装（#389）"]
}
*/
enum class DebtEventKind { LoanIssued, Payment, FullyRepaid, Delinquent, Default };

/*
{
  "責務": { "to_string": "債務イベントの種類を Issue #389 の表記（英大文字の名前）で返す" },
  "処理": ["種類ごとの表記を返す"],
  "引数": { "kind": "債務イベントの種類" },
  "戻り値": { "name": "表記（LOAN_ISSUED・PAYMENT・FULLY_REPAID・DELINQUENT・DEFAULT のいずれか）" },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view to_string(DebtEventKind kind);

/*
{
  "責務": { "DebtEvent": "1件の債務イベントを表す（テレメトリとデータセットの1行に対応する）" },
  "フィールド": {
    "kind": "イベントの種類",
    "id": "対象の債務の識別子",
    "ply": "イベントが起きた手数",
    "amount": "関係する額（発行は元本、返済は配分額、期限超過と完済と破綻は発生時点の残高）"
  },
  "補足": ["記録の順序は呼び出し順で決まり、同じ入力なら同じ列になる（決定性）"]
}
*/
struct DebtEvent {
    DebtEventKind kind = DebtEventKind::LoanIssued;
    DebtId id = 0;
    int ply = 0;
    double amount = 0.0;
};

/*
{
  "責務": { "DebtTelemetry": "債務イベントを発生順に記録する。帳簿の状態は変えず、読んだ結果だけを記録する" },
  "フィールド": {
    "events_": "記録されたイベントの列（発生順）",
    "last_status_": "債務ごとに直前に観測した状態（期限超過・完済・破綻の重複記録を防ぐ）"
  },
  "処理": [
    "record_issue で発行イベントを記録する",
    "record_repayment で返済配分ごとに PAYMENT を記録する",
    "observe で全債務の状態を手数時点で読み、状態が変わった時だけ DELINQUENT・FULLY_REPAID・DEFAULT を記録する"
  ],
  "副作用": { "events_": "各関数で追記する", "last_status_": "observe で更新する" },
  "エラー": { "invalid_argument": "手数が 0 未満、または未知の識別子" },
  "補足": ["DebtLedger への変更は行わない。候補の試算では呼ばず、採用された着手の後に呼ぶ（#378 の規則）"]
}
*/
class DebtTelemetry {
  public:
    /*
    {
      "責務": { "record_issue": "帳簿に発行された債務の LOAN_ISSUED を記録する" },
      "処理": ["識別子で債務を探し、発行手数と元本で記録する"],
      "引数": {
        "ledger": "発行後の帳簿",
        "id": "発行された債務の識別子"
      },
      "戻り値": {},
      "副作用": { "events_": "1件追記する" },
      "エラー": { "invalid_argument": "未知の識別子" }
    }
    */
    void record_issue(const DebtLedger& ledger, DebtId id);

    /*
    {
      "責務": { "record_repayment": "返済の配分ごとに PAYMENT を記録する" },
      "処理": ["配分の順に、配分先・手数・配分額で記録する"],
      "引数": {
        "allocations": "DebtLedger::repay が返した配分の一覧",
        "ply": "返済した手数（0 以上）"
      },
      "戻り値": {},
      "副作用": { "events_": "配分の件数だけ追記する" },
      "エラー": { "invalid_argument": "手数が 0 未満" }
    }
    */
    void record_repayment(const std::vector<RepaymentAllocation>& allocations, int ply);

    /*
    {
      "責務": { "observe": "手数時点の全債務の状態を読み、状態が変わった債務のイベントを記録する" },
      "処理": [
        "帳簿の発行順に各債務の状態を求める",
        "直前に観測した状態（未観測は Open）と比べ、Delinquent・Closed・Default へ変わった時だけ記録する"
      ],
      "引数": {
        "ledger": "観測する帳簿",
        "ply": "観測する手数（0 以上）"
      },
      "戻り値": {},
      "副作用": { "events_": "変化した債務のイベントを追記する", "last_status_": "観測した状態で更新する" },
      "エラー": { "invalid_argument": "手数が 0 未満" }
    }
    */
    void observe(const DebtLedger& ledger, int ply);

    /*
    {
      "責務": { "events": "記録されたイベントを発生順に返す" },
      "引数": {},
      "戻り値": { "events": "イベントの列（読み取り専用）" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] const std::vector<DebtEvent>& events() const noexcept;

    /*
    {
      "責務": { "count": "指定した種類のイベントの件数を返す（テレメトリの集計に使う）" },
      "引数": { "kind": "数える種類" },
      "戻り値": { "count": "件数" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::size_t count(DebtEventKind kind) const noexcept;

  private:
    std::vector<DebtEvent> events_{};
    std::map<DebtId, DebtStatus> last_status_{};
};

} // namespace kadoka::eggra_bank
