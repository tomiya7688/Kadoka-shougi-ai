# エッグラ銀行 v0 設計

- 目的: 現在の損失を「借金」として帳簿に記録し、返済計画・利息・満期・債務不履行で採算を管理する公式AIの純粋部分を定める。
- 状態: v0 純粋部分の実装済み（Issue #389 の一部）。債務モデル・帳簿・返済配分（返済源の対応表を含む）・与信判定・銀行スコア・債務イベントの記録（テレメトリ）・再融資の由来と Debt spiral の判定を実装した。探索・Core・EpisodeState・対局評価への接続、学習、GUI は未実装（下の未実装事項）。
- 最終確認日: 2026-12-25
- 関連文書: [ISSUES_428-357（#389 の完了条件）](../ai_catalog/ISSUES_428-357.md)、[ROM v0（同じ構成の純粋部分の例）](ROM_DISENGAGEMENT_V0.md)

## 要約

エッグラ銀行は、候補手が生む即時の損失を元本として借金に変え、返済計画の採算が取れると見込める時だけ承認する公式AIです。本ページの v0 は、債務の種類と利率、必要返済額（単利）、状態（Open・Delinquent・Closed・Default）、返済の決定的な配分、与信の判定（件数・残高・危険・返済能力の順）、採算、銀行スコアを、標準ライブラリだけの純粋関数と値型で実装します。候補の試算は帳簿を変えず、採用された着手だけを発行します。

## 範囲

- 対象: `tools/eggra_bank`（ライブラリ `kadoka_shogi_eggra_bank`、試験 `kadoka_eggra_bank_test`）、`tests/eggra_bank_test.cpp`。
- 依存: 標準ライブラリのみ。Core・探索・Episode 状態・Specialty には依存しない。
- 実装済み（v0 純粋部分）:
  - 債務の種類 `DebtType`（7 種）、状態 `DebtStatus`、返済源 `RepaymentSource`（6 種）、返済計画 `RepaymentPlan`。
  - 利率の既定値 `default_interest_rate`、必要返済額 `required_repayment`、危険度 `default_risk_from_confidence`、信用度 `credit_score`。
  - 帳簿 `DebtLedger`（発行 `issue`、決定的な返済配分 `repay`、破綻の明示 `mark_default`、状態 `status`、残高 `outstanding`、集計 `summarize`）。
  - 与信 `evaluate_loan`（試算、帳簿を変えない）、`commit_loan`（承認時だけ発行）、銀行スコア `bank_score`。
  - 債務イベント `DebtEventKind`（LOAN_ISSUED・PAYMENT・FULLY_REPAID・DELINQUENT・DEFAULT・REFINANCED・DEBT_SPIRAL）と記録 `DebtTelemetry`（発行・返済配分・状態の変化を発生順に残す。同じ状態を重複して記録しない）。
  - 再融資の由来（新規債務 ID → 充当した旧債務 ID の列）を帳簿 `DebtLedger` が持つ。連鎖の深さ `refinance_depth` と Debt spiral の判定 `is_debt_spiral`（深さが `debt_spiral_depth` 以上）。

## 未実装（依存）

| 完了条件（Issue #389）                                        | 状態  | 依存                        |
| ------------------------------------------------------- | --- | ------------------------- |
| DebtDetector（候補手の即時損失の算出）                               | 未実装 | Core の盤面差分（#217）          |
| RepaymentPlan の生成（SearchEvidence・PV からの返済事象の抽出）         | 未実装 | 探索との接続（SearchEvidence）    |
| RepaymentDetector（実際の盤面変化から返済を認識）                       | 一部  | 対応表（Space・Mobility・Structure・Initiative を含む。仮の対応、#389）と返済源で絞った配分は実装済み。盤面変化からの認識は Core の遷移（#217）が必要 |
| DebtLedgerState : EpisodeState                          | 未実装 | EpisodeState 接続（#378）     |
| candidate preview と selected move issuance の探索への組込み     | 未実装 | 探索・EpisodeState（#378）     |
| search stability・相手の抵抗・評価器の一致を含む信用度                     | 未実装 | 探索（SearchEvidence）        |
| Debt spiral の検出（新規債務が旧債務の返済に充てられた場合）                    | 一部  | 由来と連鎖の深さの判定は実装済み。充当の入力（どの旧債務に充てたか）は対局の履歴（#378）が必要 |
| 再融資（REFINANCE）と返済の部分的な引当の履歴、DEBT_SPIRAL の記録            | 一部  | 由来の記録・REFINANCED・DEBT_SPIRAL は実装済み。部分的な引当と再融資の回数上限は未実装。対局からの入力は #378 が必要 |
| Pure/Reference 登録、Engine、ベンチマーク、telemetry の保存           | 未実装 | Registry・対局評価・学習（#323 以降）。純粋な記録（DebtTelemetry）は実装済み |
| GUI（Eggra Bank Dashboard）、データセットレシピ、Merry Slime（#16）の経路 | 未実装 | GUI・学習・#16                |

## 構成

```mermaid
flowchart LR
  Req[LoanRequest] --> Eval[evaluate_loan]
  Ledger[DebtLedger] --> Eval
  Policy[LoanPolicy] --> Eval
  Eval --> Dec[LoanDecision]
  Dec --> Commit[commit_loan]
  Commit -->|承認時だけ| Ledger
  Dec --> Score[bank_score]
  Base[基準評価 BaseValue] --> Score
  Score --> Sel[選択（未実装）]
```

## 債務の式

- 必要返済額: `RequiredRepayment(t) = Principal * (1 + InterestRate * elapsed)`。`elapsed` は発行手数からの経過手数（発行前は 0）。単利で、利息は元本に対してだけ付く。
- 残高: `outstanding(t) = max(0, RequiredRepayment(t) - repaid)`。残高は保持せず、元本・利率・返済累計から手数ごとに求める。
- 状態（`status`）の判定順:
  1. 残高が 0 以下なら Closed（完済）。
  2. 破綻が明示されていれば Default。
  3. 手数が満期より前なら Open。
  4. 満期から猶予手数以内なら Delinquent（期限超過）。
  5. それ以降は Default（債務不履行）。
- 返済配分（`repay`）: 残高が正の債務を、利率の高い順、同じなら発行の古い順、同じなら識別子の小さい順に並べ、残高と残りの返済額の小さい方を順に配分する。配分の合計は返済額を超えない。
- 信用度: `CreditScore = Confidence * ExpectedRepayment / RequiredRepayment`（満期時点の必要返済額）。
- 危険度: `DefaultRisk = 1 - Confidence`。
- 採算: `LoanValue = ExpectedRepayment - Principal - Interest - DefaultRisk * Principal * penalty_ratio`。
- 与信の判定順: 未返済件数が上限以上（TooManyOpenDebts）→ 残高の合計と新規元本が残高の上限を超える（CreditLimitExceeded）→ 危険度が上限を超える（HighDefaultRisk）→ 信用度が下限未満（LowCredit）→ 承認（Approved）。
- 銀行スコア: `BankScore = BaseValue + clamp(LoanValue * tolerance_weight, 0, cap) - existing_debt_weight * 既存残高 - DefaultRisk`。ボーナスと新規の危険は承認された時だけ計上する。返済予定額は BaseValue に直接足さず、上限付きのボーナスに換算する（二重計上を防ぐ）。

## 既定値

仕様が固まっていない数値は、Issue #389 の本文にある値か、同じ Issue の探索予算の桁に合わせた。いずれも対局評価で較正する。

| 名前                                | 既定値  | 根拠（Issue #389）                    |
| --------------------------------- | ---- | --------------------------------- |
| Material の利率                      | 0.08 | 帳簿例の値                             |
| Tempo の利率                         | 0.12 | 帳簿例の値                             |
| KingSafety の利率                    | 0.25 | 帳簿例の値（高金利）                        |
| Space の利率                         | 0.05 | 本文の「低」を 0.05 とした                  |
| Mobility・Structure・Initiative の利率 | 0.10 | 未確定のため中間値                         |
| max_open_debts                    | 8    | 探索予算の max_open_debts \<= 8        |
| default_grace_plies               | 4    | 探索予算の repayment_pv_count \<= 4 の桁 |
| min_credit                        | 0.5  | 信用度の下限。確信度と返済比の中間                 |
| max_default_risk                  | 0.5  | 確信度 0.5 以上を承認の下限とする               |
| credit_limit                      | 8.0  | 帳簿例の角損 8.0 の桁                     |
| default_penalty_ratio             | 1.0  | 危険度に元本をそのまま掛ける                    |
| tolerance_weight                  | 0.5  | 採算の半分を許容ボーナスとする                   |
| tolerance_bonus_cap               | 2.0  | ボーナスの上限                           |
| existing_debt_weight              | 0.1  | 既存残高のペナルティ                        |
| debt_spiral_depth                 | 3    | 仮（#389）。再融資の連鎖がこの長さ以上で Debt spiral |

## 検証

- `tests/eggra_bank_test.cpp`（ctest 名 `kadoka_eggra_bank_test`）:
  - 利率・名前の既定値、単利の必要返済額、発行前の扱い。
  - 信用度・危険度の計算と範囲外の拒否。
  - 状態遷移（Open・Delinquent・Default・Closed）と破綻の明示。
  - 件数の上限と、返済配分の決定性（利率・発行の順）、配分の合計が返済額を超えないこと。
  - 集計（残高の合計・件数・平均利率）。
  - 与信の承認、試算（evaluate_loan）が帳簿を変えないこと、承認時だけ発行すること、4 つの不承認理由。
  - 銀行スコアの上限、承認時だけのボーナスと危険の計上、既存残高のペナルティ。
  - 債務イベントの記録: 発行・返済・期限超過・破綻・完済の発生、同じ状態の重複なし、未知の識別子と負の手数の拒否。
  - 返済源の対応表（種類ごと。未知の返済源の拒否）と、返済源で絞った配分（対応する債務だけへ配分し、対応が無ければ空・帳簿不変）。
- 返済源の仮の対応（Space・Mobility・Structure・Initiative）と、対応しない組が返済に使われないこと。
- 再融資の由来（記録・重複と循環の拒否・未知の識別子の拒否）、連鎖の深さ（由来が無ければ 0、複数の由来は最も長い連鎖 + 1）、Debt spiral の判定（設定の境界）。
- テレメトリの REFINANCED（旧債務ごと、額は旧債務の残高、由来の識別子）と DEBT_SPIRAL（1件、額は連鎖の長さ）。由来が無い・未知・負の手数は拒否し、記録を増やさない。

## テレメトリ（DebtTelemetry）

- 記録する事象: `LOAN_ISSUED`（発行時の元本）、`PAYMENT`（返済の配分ごと）、`DELINQUENT`・`DEFAULT`・`FULLY_REPAID`（状態が変わった時の残高）、`REFINANCED`（充当された旧債務ごと。額は旧債務の残高、`from` に旧債務）、`DEBT_SPIRAL`（連鎖が深さに達した時に1件。額は連鎖の長さ）。
- 観測: `observe(ledger, ply)` は帳簿の発行順に状態を読み、直前に観測した状態と違う時だけ記録する。同じ状態の再観測では記録しない。
- 規則: 帳簿は変えない。候補の試算では呼ばず、採用された着手の後に呼ぶ（#378 の規則）。
- 由来: `record_refinance(ledger, new_id, ply)` は帳簿の由来から記録する。同じ新規債務について1回だけ呼ぶ（重複の防止は呼び出し側）。充当の入力を対局の履歴から得る部分は後続単位（#378）。

## データセットとGUI（設計案・未実装）

- データセット（1債務1行）: 発行局面、種類と元本、返済計画（源・期待返済額・満期・確信度）、実際の返済履歴、実際の満期、破綻、再融資、最終結果。学習対象は RepaymentPredictor・DefaultRiskPredictor・MaturityPredictor・信用度の較正。失敗した犠牲を負例として残す。学習は対局評価の後に別単位で行う。
- GUI（Eggra Bank Dashboard）: 常時表示は総債務・与信上限・利用可能残高・平均利率・危険度・銀行の健全性。債務表は ID・種類・元本・残高・利率・満期・状態。候補には新規元本・期待返済額・利息・信用度・採算・承認可否を出す。描画は `LedgerSummary` と `DebtTelemetry` の読み取りだけで行い、AIの判断に使わない。

## 判断記録

- 残高を保持せず手数から求める: 返済累計だけを持つことで、残高と返済の食い違いと二重計上を防ぐ。
- 試算と発行を分ける: 候補の評価で帳簿を変えない（#378 の EpisodeState の規則を純粋部分で先取りする）。
- 返済予定額を BaseValue に直接足さない: 採算は上限付きのボーナスとして換算する。
- 返済源の対応（Space・Mobility・Structure・Initiative、仮、#389）: 既存の返済源 6 種から、各種の損を取り戻す源を1対1で選んだ。Space は BreakthroughGain（突破で空間を取り戻す）、Mobility は PromotionGain（成りで機動が増える）、Structure は ForcedSequenceGain（強制手順で構造を整える）、Initiative は InitiativeConversion（主導権の転換）。最も単純な表とし、入力や閾値を持たせない（閾値を持つ判定は盤面の認識が要るため Core の遷移（#217）の後）。
  - 退けた案1: 対応させず未定のままにする。前版の方式で、返済の判定が無いまま配分の効果を検証できない。
  - 退けた案2: Structure を対応させない（安全側）。強制手順の対応が Tempo と重なるが、構造の損を返済できる源が無いと Structure の債務は必ず不履行になるため、対応を置いた。対局評価で見直す。
- 再融資の由来は帳簿が持つ（新規債務 ID → 充当した旧債務 ID の列）: 由来を帳簿に置くことで、連鎖の深さと Debt spiral を帳簿だけから決定的に求められる。由来は旧から新への一方向（旧の ID が小さい）で、循環しない。
  - 退けた案1: 由来をテレメトリ側だけに持つ。テレメトリは読み取りだけの記録のため、判定の入力にできず、判定が二箇所に分かれる。
  - 退けた案2: 債務の発行に由来を含める。充当は発行の後に採用された着手で決まるため、発行と分けて記録する（試算では記録しない、#378 の規則）。
- Debt spiral の判定は連鎖の深さで行う: 新規債務が旧債務の返済に充てられ、その連鎖が `debt_spiral_depth`（仮の既定値 3、#389）以上になった時を Debt spiral とする。退けた案: 充当の割合（新規元本に対する返済額の比）で判定する案は、充当額を帳簿が持たない段階では入力が無いため採らなかった。
- 公式既定の再融資の回数上限は未実装。上限の値は対局評価で決める（未解決事項）。

## 未解決事項

- 既定値（上の表）は v0 の初期値であり、対局評価での較正が必要。
- 利率が 1 手あたりの単利のため、長い満期では必要返済額が大きくなる。較正の対象に含める。
- Default の猶予（4 手）は探索予算の桁からの推定であり、実測で定める。
- 再融資の回数上限（公式既定）と部分的な引当は未実装。対局評価で上限の値を決める。
- 返済源の仮の対応（Space・Mobility・Structure・Initiative）と `debt_spiral_depth`（3）は仮の値（#389）であり、対局評価で較正する。

## 仕様不足（#389）

Issue #389 の本文だけでは決まらず、v0 では推測で数値や方式を選ばなかった点を挙げる。いずれも対局評価または設計の確定で決める。

- 複利の扱い: 本文は「単利」と「bounded compound research preset」を併記し、preset の条件（上限・複利の回数）が未定義（#389）。v0 は単利だけを実装した。
- 正規化の単位: 「各 component を normalized debt unit へ変換して合成」とあるが、変換の係数と単位の定義が無い（#389）。v0 は各債務の元本を変換せず、種類をまたぐ合成の式は定義していない。
- CreditLimit: 「固定/簡単な dynamic limit」とあるが、動的な式の入力（BaseValue・安定性・返済履歴・信用度）の重みが無い（#389）。v0 は固定の上限だけを持つ。
- 信用度の入力: 探索の安定性・相手の抵抗・評価器の一致・代替の返済経路の算出方法が無い（#389）。v0 は確信度（Confidence）だけを入力にする。
- 既存評価との二重計上の回避: 「adjustment 方式を選ぶ」とあるが、既存の探索評価に将来利益が含まれるかの判定基準が無い（#389）。v0 は BaseValue に返済予定額を足さず、上限付きのボーナスとする。
- DefaultPenalty と猶予: 破綻時の罰則の大きさと、満期後の猶予手数が未定義（#389）。v0 の猶予は仮の値（4 手）で、対局評価で定める。
- 返済の認識（RepaymentDetector）: 種類ごとの「盤面変化による返済」の条件（例: 駒の取り返し・主導権の回復・玉の囲いの復旧）の閾値が無い（#389）。Core の遷移（#217）の後に定める。
- 返済源の対応: DebtType 7 種のうち Space・Mobility・Structure・Initiative の返済源の対応が無い（#389）。v0 の仮の対応は「判断記録」を参照する。
- 再融資の回数上限と Debt spiral の閾値: 公式既定の上限と「主に旧債務の返済に充てた」と判定する比率が無い（#389）。v0 の Debt spiral は連鎖の深さ 3 を仮の値とする。
- 債務エントリの項目: 実装着手仕様 v2（Debt{loss,expected_recovery,deadline,plan}）と v3（発生原因・単位・期限・返済条件・依存）の項目が一致しない。「依存」の中身が未定義（#389）。v0 の DebtEntry は種類・元本・利率・発行手数・返済累計・返済計画を持ち、期限と依存は持たない。
- 規則の適用範囲: 「探索枝ごとに帳簿をコピーし実着手のみ commit」は探索への接続（#378）の後に決める（#389）。
