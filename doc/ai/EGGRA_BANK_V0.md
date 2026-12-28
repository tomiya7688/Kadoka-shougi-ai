# エッグラ銀行 v0 設計

- 目的: 現在の損失を「借金」として帳簿に記録し、返済計画・利息・満期・債務不履行で採算を管理する公式AIの純粋部分を定める。
- 状態: v0 実装済み（Issue #389）。帳簿・検出・返済・与信・EpisodeState・telemetry・Pure/Reference を実装した。探索・Engine への接続は未接続、GUI とデータセットは設計のみ。
- 最終確認日: 2026-12-28
- 関連文書: [ISSUES_428-357（#389 の完了条件）](../ai_catalog/ISSUES_428-357.md)、[ROM v0（同じ構成の純粋部分の例）](ROM_DISENGAGEMENT_V0.md)

## 要約

エッグラ銀行は、候補手が生む即時の損失を元本として借金に変え、返済計画の採算が取れると見込める時だけ承認する公式AIです。本ページの v0 は、債務の種類と利率、必要返済額（単利）、状態（Open・Delinquent・Closed・Default）、返済の決定的な配分、与信の判定（件数・残高・危険・返済能力の順）、採算、銀行スコアを、純粋関数と値型で実装します。Core の局面から損失と返済を検出し、`EpisodeState` として一局の帳簿を持ちます。候補の試算は帳簿を変えず、採用された着手だけを発行します。

## 範囲

- 対象: `tools/eggra_bank`、`tests/eggra_bank_test.cpp`、`tests/eggra_bank_episode_test.cpp`。
- ライブラリ: `kadoka_shogi_eggra_bank`（標準ライブラリのみ。債務モデル・帳簿・与信・telemetry・Pure/Reference）と `kadoka_shogi_eggra_bank_episode`（Core と `EpisodeState` に依存。検出・返済計画・`DebtLedgerState`）。

## 検出・返済・EpisodeState

- 駒の価値は角を 8 とする単位です。駒の損得は盤上と持駒の差の半分にするため、角を 1 枚捨てると元本は 8 になります。
- DebtDetector（`detect_debts`）: 駒損は相手の駒取りと自分の同じマスの取り返しまでを読みます。玉形は「周囲 8 マスの味方の数 - 相手の利きがあるマスの数」の低下です。手損は取りも成りもしない玉以外の駒の後退です。
- 返済計画（`build_repayment_plan`）: 最大 4 本の読み筋を進め、返済が現れた本数の割合を確信度、その平均を見込み額、最後の返済の手数の最大を満期にします。
- RepaymentDetector（`DebtLedgerState::on_transition`）: 駒得と囲いの回復は相手の応手まで進んだ時点で、同じ種類の債務へ返済します。取り合いの途中を返済に数えないためです。手損は自分の王手で返済します。
- 候補は `preview`（帳簿の写し）で試算し、`select` した手が実際に指された時だけ発行します。1 手の申込みに否認が 1 件でもあれば、発行せず `LOAN_REJECTED` を記録します。
- 完済した債務は確定し、以後は利息が付きません。

```cpp
DebtLedgerState state(Color::Black);
state.on_game_start(start);
auto preview = state.preview(position, move, continuations, base_value);
state.select(move, preview);
state.on_transition(position, move, position.after_move(move));
```

## 接続部分（未接続）

| 接続の口                             | つなぐ相手                                 |
| -------------------------------- | ------------------------------------- |
| `preview` の `continuations`      | 探索の SearchEvidence（PV。#217 の Core 探索） |
| `preview` / `select` の呼び出しと候補の選択 | Engine・Registry（#217、#378 の実行側）       |
| `events()` の保存と表示                | 対局実行の記録と GUI（#323）                    |

探索の安定性・相手の抵抗・評価器の一致による信用度の補正、Debt spiral の検出、再融資（研究 preset）、ベンチマーク、Merry Slime（#16）の経路は、完了条件の外または接続先が必要なため実装していません。

## telemetry と Pure/Reference

- `events()` の各事象を `eggra_bank_telemetry_v1` の JSON Lines にします。事象は LOAN_ISSUED・LOAN_REJECTED・PAYMENT・FULLY_REPAID・DELINQUENT・DEFAULT です。
- `evaluate_pure` が Issue #389 の 7 個の `pure_*_v1` を機械名で提供します。

## GUI 設計（Eggra Bank Dashboard）

実装は #323 の GUI 側で行います。データ元は次のとおりです。

| 表示                                                      | データ元                                                 |
| ------------------------------------------------------- | ---------------------------------------------------- |
| Total Debt・Average Interest                             | `ledger().summarize(ply)`                            |
| Credit Limit・Available Credit                           | `LoanPolicy.credit_limit` と残高との差（下限 0）               |
| Default Risk・Bank Health                                | 未返済の `1 - confidence` の残高加重平均。Health は延滞・破綻の有無で 3 段階 |
| 債務表（ID・Type・Principal・Outstanding・Rate・Maturity・Status） | `ledger().entries()` と `status`、`outstanding`        |
| 候補欄                                                     | `MovePreview` の `requests` と `decisions`             |
| 事象欄                                                     | `events()`                                           |

Status の表示は Open、Delinquent を LATE、Default を DEFAULT にします。エッグラの台詞は表示層だけに置き、AI の本体と分けます。

## データセットレシピ

- 1 行の単位: 債務 1 件。`(game_id, debt_id)` をキーに telemetry を束ねます。
- 入力: 発行時の SFEN と指し手、種類、元本、見込み返済額、満期、確信度。SFEN・指し手・`game_id` は対局実行側が付けます。
- ラベル: 実際の返済額の合計、完済の手数、DEFAULT の有無、対局結果。再融資は v0 では常に無しです。
- 除外: `LOAN_REJECTED` は別の集合にします。終局時に未返済の債務は打ち切り（censored）とし、DEFAULT にしません。
- 分割: 対局単位で train・validation・test に分け、同じ対局を跨がせません。失敗した犠牲（DEFAULT）の割合を記録し、間引きません。
- 由来: 自己対局・外部棋譜・生成データを別の由来として管理します。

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
  Score --> Sel[選択（未接続）]
```

## 債務の式

- 必要返済額: `RequiredRepayment(t) = Principal * (1 + InterestRate * elapsed)`。`elapsed` は発行手数からの経過手数（発行前は 0）。単利で、利息は元本に対してだけ付く。
- 残高: `outstanding(t) = max(0, RequiredRepayment(t) - repaid)`。残高は保持せず、元本・利率・返済累計から手数ごとに求める。
- 状態（`status`）の判定順:
  1. 残高が 0 以下なら Closed（完済）。
  1. 破綻が明示されていれば Default。
  1. 手数が満期より前なら Open。
  1. 満期から猶予手数以内なら Delinquent（期限超過）。
  1. それ以降は Default（債務不履行）。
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

## 検証

- `tests/eggra_bank_test.cpp`（ctest 名 `kadoka_eggra_bank_test`）:
  - 利率・名前の既定値、単利の必要返済額、発行前の扱い。
  - 信用度・危険度の計算と範囲外の拒否。
  - 状態遷移（Open・Delinquent・Default・Closed）と破綻の明示。
  - 件数の上限と、返済配分の決定性（利率・発行の順）、配分の合計が返済額を超えないこと。
  - 集計（残高の合計・件数・平均利率）。
  - 与信の承認、試算（evaluate_loan）が帳簿を変えないこと、承認時だけ発行すること、4 つの不承認理由。
  - 銀行スコアの上限、承認時だけのボーナスと危険の計上、既存残高のペナルティ。
  - 完済後の利息停止、種類を限った返済、Pure/Reference、telemetry の行。
- `tests/eggra_bank_episode_test.cpp`: 検出（先後反転を含む）、返済計画、試算の非変更、発行・返済・延滞・破綻、空の読み筋と別の手の扱い。

## 判断記録

- 駒損は 2 手の読み（相手の駒取りと取り返し）にした。指した直後の差では自分の手で駒損が出ず、探索の PV に頼ると探索の接続まで検出できないため。

- 確信度は読み筋の割合にした。呼び出し側が固定値を与える案は、根拠の無い承認になるため退けた。

- 返済は種類ごとに分けた。全種類へ流用する案は、駒得で玉形の債務が消えるため退けた。

- 否認された手が指された場合は発行しない（`commit_loan` と同じ扱い）。強制的に記帳する案は、与信の上限を超える帳簿になるため退けた。

- 残高を保持せず手数から求める: 返済累計だけを持つことで、残高と返済の食い違いと二重計上を防ぐ。

- 試算と発行を分ける: 候補の評価で帳簿を変えない（#378 の EpisodeState の規則を純粋部分で先取りする）。

- 返済予定額を BaseValue に直接足さない: 採算は上限付きのボーナスとして換算する。

## 未解決事項

- 既定値（上の表）は v0 の初期値であり、対局評価での較正が必要。
- 利率が 1 手あたりの単利のため、長い満期では必要返済額が大きくなる。較正の対象に含める。
- Default の猶予（4 手）は探索予算の桁からの推定であり、実測で定める。
