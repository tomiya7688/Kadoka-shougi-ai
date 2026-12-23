# エッグラ銀行 v0 設計

- 目的: 現在の損失（駒損・手損・玉形悪化）を「借金」として帳簿に記録し、返済計画・利息・期限・債務不履行で採算を管理する公式AIの v0 仕様を定める。
- 状態: v0 実装（Issue #389 の一部）。帳簿・利息・期限・債務不履行・承認・按分返済・評価 DebtBankObjective を実装済み。探索証拠からの提案の作成、動的な与信上限、テレメトリ、Pure/Reference、GUI、データセットは未実装（後続単位）。
- 最終確認日: 2026-12-23
- 関連文書: [ISSUES_428-357（#389 の完了条件）](../ai_catalog/ISSUES_428-357.md)、[Specialty 共通骨組み](../../tools/specialty)、[シーソー v1](SEESAW_V1.md)、[メタルスライムのロム v0](ROM_DISENGAGEMENT_V0.md)

## 要約

エッグラ銀行は「損を借金として明示的に記録し、将来の返済で採算が取れるなら一時的な損失を受け入れる」公式AIです。
「犠牲は将来効くかもしれない」という曖昧な評価をやめ、**何を借り、何で、いつまでに返す予定か**を `DebtLedgerState`（EpisodeState）に持たせます。
借金は負債として残り、未返済の残高は既存の評価から減点され続けます。返済が期限までに進まなければ債務不履行として記録します。

## 範囲

- 対象: `tools/specialty`（`kadoka_shogi_specialty` の一部）、試験 `kadoka_debt_bank_test`（`tests/debt_bank_test.cpp`）。
- 実装済み（v0）:
  - 借金の種類 `DebtType`（Material・Tempo・KingSafety）と状態 `DebtStatus`（Open・Delinquent・Closed・Defaulted）。
  - 借金の帳簿 `DebtEntry`・`DebtLedgerState`（EpisodeState。採用された着手だけで更新）。
  - 損失から借金の候補を作る `detect_debts`（DebtDetector に相当。期待返済額は元本の比で按分し二重計上しない）。
  - 利息（元本×(1+利率×経過手数)）、期限、債務不履行（期限超過の判定と猶予）。
  - 承認 `evaluate_loan`（件数・露出・信用度・債務不履行リスク）と、候補の判定だけを行う `preview_loans`、選ばれた手だけで発行する `issue_loans`。
  - 取った駒による駒損の返済（`on_transition`）と、種類を指定した按分返済 `apply_repayment`（発生の古い順）。
  - 評価 `DebtBankObjective`（SpecialtyObjective）。承認された採算から既存残高の減点を引き、[-1,1] に収める。
- 後続単位（未実装）: 下の「未解決事項」を参照。

## 構成

```mermaid
flowchart LR
  Prop[DebtProposal<br/>探索証拠から呼び出し側が作る] --> Det[detect_debts]
  Det --> Req[借金の候補]
  Req --> Prev[preview_loans<br/>帳簿は変えない]
  Prev --> Obj[DebtBankObjective<br/>候補のスコア]
  Sel[選ばれた手] --> Iss[issue_loans<br/>帳簿へ発行]
  Trans[on_transition<br/>取った駒の返済・期限] --> Ledger[DebtLedgerState]
  Iss --> Ledger
  Obj -.読むだけ.-> Ledger
```

## 仕様（v0）

### 単位と借金

- 単位は歩（歩1枚 = 1）。駒損は駒の価値を歩単位で扱う（取った駒の価値は基の駒種の価値。成駒は基の駒種に戻す）。
- `DebtEntry` は `id`・`type`・`principal`（元本）・`interest_rate`・`issued_ply`・`maturity_ply`・`repaid`・`repayment_confidence`・`default_risk`・`plan`・`status` を持つ。
- 帳簿の `entries` は発行順（id 昇順）で保持する。

### 利息と満期

- 必要返済額: `required(t) = principal × (1 + interest_rate × 経過手数)`。
- 未返済残高: `outstanding(t) = max(0, required(t) − repaid)`。
- 利率は種類ごとに固定（`DebtBankConfig`）。Material は中、Tempo は局面依存、KingSafety は高い。

### 承認

- 信用度: `CreditScore = repayment_confidence × expected_repayment ÷ required_at_maturity`。
- 承認条件（順に判定し、最初に外れた理由を `LoanReject` に残す）:
  1. 未返済件数 < `max_open_debts`（OpenDebts）
  2. 既存の未返済残高 + 満期の必要返済額 ≤ `max_total_exposure`（Exposure）
  3. CreditScore ≥ `min_credit`（Credit）
  4. `default_risk` ≤ `max_default_risk`（DefaultRisk）
- 採算: `LoanValue = expected_repayment − principal − interest − default_risk × default_penalty`。

### 期限と債務不履行

- 残高が0になったら Closed。
- 期限到来時、Open のままで一部返済済みなら Delinquent、無返済なら Defaulted。
- Delinquent は期限から `grace_plies` 手を過ぎたら Defaulted。Defaulted は終端。

### 返済

- 取った駒（`on_transition` で移動先に駒がある時）は Material 借金の返済として充当する。
- `apply_repayment(type, amount)` は種類が一致する未返済の借金へ、発生の古い順に残高まで充当する。残りは次の借金へ回す。
- 期待返済額は、同じ提案に含まれる借金どうしで元本の比により按分する（同じ将来利益を複数の借金で二重計上しない）。

### 評価と候補

- `DebtBankObjective::evaluate` は帳簿を変更しない（`preview_loans` のみ使う）。
- `score = clamp((承認採算の合計 − existing_outstanding × existing_penalty_per_unit) ÷ score_scale, −1, 1)`。
- `confidence` は承認された借金の信用度の平均を [0,1] に丸めた値。承認がなければ 0。
- 帳簿の変更は、選ばれた手に対する `issue_loans` と、採用された着手ごとの `on_transition` だけで行う。

### 設定値

`DebtBankConfig` の既定値は v0 の仮の値であり、実測後に定める（Issue #389）。

| 項目 | 既定値 | 意味 |
| --- | --- | --- |
| `max_total_exposure` | 12.0 | 未返済の元本と利息の上限（歩） |
| `max_open_debts` | 8 | 同時の未返済件数（#389 の v0 上限） |
| `min_credit` | 1.0 | 最小の信用度 |
| `max_default_risk` | 0.3 | 最大の債務不履行リスク |
| `default_penalty` | 2.0 | 債務不履行の罰則（歩） |
| `existing_penalty_per_unit` | 0.05 | 既存残高1歩あたりの減点 |
| `score_scale` | 4.0 | 採算をスコアへ収める除数 |
| `grace_plies` | 4 | 期限超過後の猶予手数 |
| `rate_material` / `rate_tempo` / `rate_king_safety` | 0.08 / 0.12 / 0.25 | 1手あたりの単利 |

## 未解決事項（後続単位）

- 探索証拠（PV・SearchEvidence）から `DebtProposal` を作る供給元が未実装。現状は呼び出し側が与える。
- Tempo・KingSafety の返済の検出（主導権の回復・玉形の回復）は未実装。現状は `apply_repayment` で呼び出し側が与える。
- 動的な与信上限（現在の評価・局面の安定性・返済履歴から算出）は未実装。v0 は固定値。
- 再融資（REFINANCE）、債務スパイラルの検出、テレメトリ（DebtSpiralScore 等）は未実装。
- Pure / Reference の `pure_*_v1` 参照実装、GUI（Eggra Bank Dashboard）、データセットの作り方は未実装。
- 既存の探索（Specialty の Registry）への登録と固定条件の対局比較は未実装。
