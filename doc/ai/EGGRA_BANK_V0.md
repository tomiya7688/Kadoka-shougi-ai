# エッグラ銀行 v0（債務台帳・利息・期限・融資承認）

- 目的: Issue #389 のエッグラ銀行（損失を借金として帳簿へ記録し、将来の返済で採算を取る公式AI）のうち、探索に依存しない債務台帳の部分を定めます。
- 状態: v0 実装（台帳・利息・期限・融資承認・銀行スコアの式。探索と返済検出は未接続）
- 最終確認日: 2026-12-23
- 承認: 未承認（主担当の判断待ち）
- 親ページ: [設計書の目次](../README.md)
- 関連: [Specialty 共通基盤（EpisodeState）#378](../ai_catalog/ISSUES_428-357.md)、[探索要求 Search Request v1（#217）](../specifications/SEARCH_REQUEST_V1.md)

## 要約

一局中の損失を `DebtEntry` として台帳（`DebtLedgerV0`）に記録し、利息・期限・残額・状態（Open・Delinquent・Closed・Default）を管理します。台帳は `EpisodeState` の一種で、採用された着手の後にだけ手数と期限を進めます。候補手の試算評価では台帳を変えず、融資の承認と銀行スコアは純粋な式で求めます。

## 対象と対象外

| 項目                                     | 扱い       | 根拠                               |
| -------------------------------------- | -------- | -------------------------------- |
| DebtType・DebtEntry・RepaymentPlan       | 実装       | Issue #389 の Debt Ledger         |
| DebtLedger（EpisodeState）・発行・古い順の返済配分   | 実装       | #378 の EpisodeState に従う          |
| Interest（単利）・Maturity・延滞と Default      | 実装       | 利息 `required_repayment`、期限は手数で判定 |
| CreditLimit・件数上限・残額上限                  | 実装（固定の値） | 仮の値は #389 を同じ行に記す                |
| LoanApproval・CreditScore・BankScore     | 実装（式のみ）  | Issue #389 の式に従う                 |
| 候補手の探索（SearchEvidence からの返済源抽出）        | 対象外      | #217（履歴つき探索）の完了後に接続する            |
| RepaymentDetector（盤面変化からの返済認識）         | 対象外      | 返済源の検出は探索証拠に依存する（#217）           |
| Pure / Reference・GUI・Telemetry・Dataset | 対象外（後続）  | Issue #389 の後続項目                 |

## 構成

- `tools/specialty/include/kadoka/specialty/eggra_bank_ledger.hpp` と `tools/specialty/src/eggra_bank_ledger.cpp`: 借金の型、台帳、利息・信用度・採算・承認・銀行スコアの式。
- `tests/eggra_bank_test.cpp`: 検証（CTest 名 `kadoka_eggra_bank_test`）。
- `CMakeLists.txt`: `kadoka_shogi_specialty` へのソース追加と、テストの追加のみ。

## 計算の定義

- 必要返済額: `元本 × (1 + 利率 × 経過手数)`。経過手数は発行手数からの差で、負にならない。
- 信用度: `確度 × 見込み返済額 ÷ 必要返済額`。必要返済額が0以下なら 0。
- 融資の採算: `見込み返済額 − 元本 − (元本 × 利率 × 期間) − Default 罰則`。
- 融資の承認: 信用度が `min_credit` 以上、かつ Default 危険度が `max_default` 以下。
- 銀行スコア: `基礎値 + 融資の採算 − existing_debt_penalty × 既存残額 − default_risk_weight × 新規の Default 危険度`。基礎値と返済見込みを二重に数えないため、返済見込みは融資の採算にだけ入れる。

## 状態遷移

- 発行: 状態は Open。件数上限と残額上限（`can_issue`）を超える時は発行せず、`std::nullopt` を返す。
- 手数が進む時: 残額0は Closed。期限到来かつ残額ありは Delinquent。期限後の猶予（`default_grace_plies`）を過ぎた残額ありは Default。
- 返済: 未返済（Open・Delinquent）を発行順（古い順）に減らす。残額0で Closed。Default の借金への返済は v0 では配分しない。

## 仮の値（#389）

以下はすべて仮の値で、実測の後に決めます。値の行には Issue 番号を同じ行に記します。

| 項目                   | 仮の値                                                                                              | 扱い                           |
| -------------------- | ------------------------------------------------------------------------------------------------ | ---------------------------- |
| 単利率（種類ごと）            | Material 0.08・Tempo 0.12・KingSafety 0.25・Space 0.05・Mobility 0.10・Structure 0.10・Initiative 0.12 | `BankConfigV0`。#389          |
| 同時の未返済件数の上限          | 8                                                                                                | `max_open_debts`。#389        |
| 未返済残額の合計の上限          | 10.0                                                                                             | `credit_limit`。#389          |
| 融資承認の信用度の下限          | 0.5                                                                                              | `min_credit`。#389            |
| 融資承認の Default 危険度の上限 | 0.3                                                                                              | `max_default`。#389           |
| 期限後の猶予手数             | 0                                                                                                | `default_grace_plies`。#389   |
| 既存残額の控除の重み           | 0.5                                                                                              | `existing_debt_penalty`。#389 |
| 新規 Default 危険度の控除の重み | 2.0                                                                                              | `default_risk_weight`。#389   |

## 未解決事項

- 候補手の探索と返済源の検出（#217 の履歴つき探索に依存）。
- 返済源（`RepaymentSource`）ごとの回収の判定と、`DebtType` ごとの返済認識（RepaymentDetector）。
- Default 罰則の値と、同一の future event を複数の借金へ二重計上しない配分（v0 は古い順だけ）。
- Pure / Reference、GUI（#323）、Telemetry、Dataset の記録。

## 検証

- 正常系: 必要返済額の式、古い順の返済配分、残額0での Closed、件数上限と残額上限、融資の承認、銀行スコアの式。
- 異常系: 元本が0以下・有限でない、確度や危険度が 0〜1 の外、期限が発行手数以下、返済額が負。いずれも `invalid_argument`。
- 候補の試算評価: `can_issue` は台帳を変えない。
- 完了条件: `ctest -R kadoka_eggra_bank_test` が成功すること。
