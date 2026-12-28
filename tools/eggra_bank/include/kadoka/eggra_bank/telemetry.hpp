#pragma once

// エッグラ銀行（Issue #389）の帳簿の事象を JSON Lines（schema eggra_bank_telemetry_v1）で保存する。
// 依存: kadoka_shogi_eggra_bank（debt_model）。標準ライブラリのみ。

#include "kadoka/eggra_bank/debt_model.hpp"

#include <string>

namespace kadoka::eggra_bank {

// 保存形式の版の名前（各行の schema に入る）
inline constexpr const char* kTelemetrySchema = "eggra_bank_telemetry_v1";

/*
{
  "責務": { "BankEventKind": "帳簿の事象の種類（発行・否認・返済・完済・期限超過・債務不履行）を表す" },
  "補足": ["DEBT_SPIRAL と REFINANCED は v0 の対象外（Issue #389 の研究 preset）"]
}
*/
enum class BankEventKind { LoanIssued, LoanRejected, Payment, FullyRepaid, Delinquent, Default };

/*
{
  "責務": { "BankEvent": "帳簿の事象1件を保持する（telemetry とデータセットの共通の行）" },
  "フィールド": {
    "kind": "事象の種類",
    "ply": "事象が起きた手数",
    "debt_id": "対象の債務の識別子（否認は 0）",
    "type": "債務の種類",
    "amount": "発行と否認は元本、返済は配分額、状態の事象は 0",
    "outstanding": "事象の後の対象債務の残高",
    "total_outstanding": "事象の後の帳簿全体の残高",
    "expected_repayment": "返済計画の見込み返済額",
    "expected_maturity": "返済計画の満期の手数",
    "confidence": "返済計画の確信度"
  }
}
*/
struct BankEvent {
    BankEventKind kind = BankEventKind::LoanIssued;
    int ply = 0;
    DebtId debt_id = 0;
    DebtType type = DebtType::Material;
    double amount = 0.0;
    double outstanding = 0.0;
    double total_outstanding = 0.0;
    double expected_repayment = 0.0;
    int expected_maturity = 0;
    double confidence = 0.0;
};

/*
{
  "責務": { "to_string(BankEventKind)": "事象の種類の名前を返す" },
  "引数": { "kind": "事象の種類" },
  "戻り値": { "name": "LOAN_ISSUED などの大文字の名前" },
  "エラー": { "invalid_argument": "未知の種類" }
}
*/
std::string_view to_string(BankEventKind kind);

/*
{
  "責務": { "event_to_json_line": "事象を改行なしの1行の JSON にする" },
  "引数": { "event": "保存する事象" },
  "戻り値": { "line": "1行の JSON 文字列" },
  "エラー": { "invalid_argument": "数値が有限でない" }
}
*/
std::string event_to_json_line(const BankEvent& event);

/*
{
  "責務": { "append_event_line": "事象をファイルの末尾に1行追記する" },
  "引数": { "path": "追記先", "event": "保存する事象" },
  "戻り値": {},
  "副作用": { "path": "1行追記する（無ければ作る）" },
  "エラー": { "invalid_argument": "数値が有限でない", "runtime_error": "開けない、または書けない" }
}
*/
void append_event_line(const std::string& path, const BankEvent& event);

} // namespace kadoka::eggra_bank
