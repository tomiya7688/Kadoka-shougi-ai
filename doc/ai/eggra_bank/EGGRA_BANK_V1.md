# エッグラ銀行 v1（借金台帳と融資判定）

- 目的: 現在の損失を「借金（Debt）」として帳簿に記録し、返済計画と利息・期限・不履行で採算を判定する仕組みの仕様を、実装前に確定します。
- 状態: v1 仕様（数値は仮の値で、#389 を付けた行は実測後に定義します）
- 最終確認日: 2026-12-22
- 承認: 主担当 / 承認日: 2026-12-22
- 関連: [エッグラ銀行（Issue #389）](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/389)、[番犬ヌーヌー Opening Territory v1](../banken_nunu/BANKEN_NUNU_TERRITORY_V1.md)、[設計書の目次](../../README.md)

## 要約

エッグラ銀行は、候補手が生む即時の損失（駒損・手損・玉形悪化など）を `DebtEntry` として帳簿（`DebtLedger`）に発行し、返済計画（`RepaymentPlan`）の見込みで採算を判定する公式 AI の部品です。融資の承認は `CreditLimit`・`CreditScore`・`DefaultRisk` で決め、通過した融資だけを `BankScore` の有界な補正に使います。候補の判定は帳簿を変えず（preview）、実際に選ばれた手だけを発行します。返済は決定的な規則（利率の高い借金から順に充当）で配分します。

本 v1 は、ゲーム非依存の Python 標準ライブラリ部品です（`tools/eggra_bank/eggra_bank_ledger.py`）。局面と手は扱わず、数値（損失・返済見込み・手数）だけを入力にします。将棋の探索への接続（SearchEvidence からの返済見込みの抽出）は後続です（残りの節を参照）。

## 学習の扱い

v1 は機械学習を作りません。Issue #389 が求める「借金の記録・返済・融資判定」は、ルールで決まる台帳の仕組みで足ります。学習は、Issue が後続として挙げる `RepaymentPredictor`・`DefaultRiskPredictor`・`MaturityPredictor`・`CreditScore calibration` にだけ関係し、学習データの収集（dataset recipe）と合わせて後続 Issue で扱います。学習を入れる場合も、自己対局の結果から数値を自動で更新する経路は別途設計します。v1 の数値は `EggraBankPolicy` に固定値として置き、手で書き換える前提で設計書に根拠を書きます。

## 数値の扱い

- v1 の数値（利率・上限・閾値）は全て `EggraBankPolicy` の既定値で、仮の値です。各行に #389 を付けます。
- リーグ結果から数値を自動で更新する経路は v1 では作りません。採用条件（同一条件の未学習評価で、固有目的が改善し既存制約を満たすこと）を満たす実測の後に、値を決めます。

## 型

### DebtType（借金の種類）

`Material`（駒損）、`Tempo`（手損）、`KingSafety`（玉形悪化）、`Space`（空間）、`Mobility`（機動力）、`Structure`（構造）、`Initiative`（主導権）の 7 種類です。単位は揃えず、各種類の損失を呼び出し側が正規化した「借金単位」の数値として渡します。

### RepaymentSource（返済源）

`MaterialRecovery`、`PromotionGain`、`KingAttackGain`、`BreakthroughGain`、`InitiativeConversion`、`ForcedSequenceGain` の 6 種類です。返済源は「なぜ返せると見込んだか」の記録で、v1 では判定に使いません。

### RepaymentPlan（返済計画）

| フィールド                   | 意味                         |
| ----------------------- | -------------------------- |
| `source`                | 返済源（RepaymentSource）       |
| `expected_repayment`    | 返済見込み額（0 以上）               |
| `expected_maturity_ply` | 返済の見込み手数（記録用。v1 の判定には使わない） |
| `confidence`            | 返済の確からしさ（0 から 1）           |

### DebtEntry（借金 1 件）

| フィールド           | 意味                                       |
| --------------- | ---------------------------------------- |
| `debt_id`       | 借金の識別子（台帳が `D1`、`D2` の順に付ける）             |
| `debt_type`     | DebtType                                 |
| `principal`     | 元本（0 より大きい）                              |
| `interest_rate` | 利率（DebtType ごとの既定値。0 以上）                 |
| `issued_ply`    | 発行した手数                                   |
| `maturity_ply`  | 満期の手数（`issued_ply` より大きい）                |
| `balance_ply`   | `outstanding` を確定した手数（発行時は `issued_ply`） |
| `outstanding`   | `balance_ply` 時点の未返済残高（利息込み）             |
| `status`        | DebtStatus                               |
| `plan`          | RepaymentPlan                            |

### DebtStatus（状態）

- `OPEN`: 満期前で残高がある。
- `CLOSED`: 残高が 0 になった（全額返済）。
- `DELINQUENT`: 満期を過ぎ、残高がある（延滞）。
- `DEFAULT`: 返済計画が崩れた、または延滞が猶予を超えた（不履行）。

## 利息・満期・不履行

- 必要返済額 `required_repayment(entry, ply) = outstanding * (1 + interest_rate * max(0, ply - balance_ply))`。利息は単利で、残高を確定した手数から数えます。
- 満期時点の必要返済額は `principal * (1 + interest_rate * (maturity_ply - issued_ply))`（`required_at_maturity`）です。
- 満期を過ぎて残高があると `DELINQUENT` になります。`DELINQUENT` のまま `default_grace_ply`（既定 4 手。#389）を超えると `DEFAULT` になります。
- 返済の見込みが崩れた場合は、呼び出し側が `declare_default` で `DEFAULT` にします（探索で返済の根拠が消えたことの判定は後続）。

## 与信と融資判定

- `CreditLimit`: 基準の有効与信 `credit_base_limit * stability`（stability は 0 から 1）を、`credit_max_limit` で頭打ちにします。基準局面の評価（`base_value`）が `credit_floor_base` 以下なら 0 です（#389）。
- `total_exposure`: `OPEN` と `DELINQUENT` の残高の合計です。`DEFAULT` と `CLOSED` は含めません。
- `CreditScore = confidence * expected_repayment / required_at_maturity`。
- `DefaultRisk`: 候補ごとに呼び出し側が 0 から 1 で渡します。
- `LoanValue = expected_repayment - required_at_maturity - default_risk * principal * default_penalty_weight`。

判定の順は次のとおりです（最初に当たった理由を返します）。

1. `INVALID_PRINCIPAL`: 元本が 0 以下。
1. `OPEN_LIMIT`: 未返済の件数が `max_open_debts`（既定 8。#389）に達している。
1. `CREDIT_LIMIT`: `total_exposure + principal` が与信上限を超える。
1. `LOW_CREDIT`: `CreditScore < min_credit_score`（既定 1.0。#389）。
1. `HIGH_DEFAULT_RISK`: `default_risk > max_default_risk`（既定 0.3。#389）。
1. `APPROVED`: 上の条件を全て通過。

## BankScore（評価への補正）

```
BankScore = BaseValue + bonus - existing_penalty - default_risk * new_default_weight
```

- `BaseValue` は呼び出し側の探索評価です。返済見込み（`expected_repayment`）を含めません。返済による将来の利益は `bonus` の 1 回だけに使い、二重計上を防ぎます。
- `bonus = clamp(LoanValue, 0, loan_bonus_cap)`（承認時のみ。`loan_bonus_cap` は既定 2.0。#389）。
- `existing_penalty`: `OPEN` と `DELINQUENT` の残高 × `existing_debt_weight`（既定 0.5。#389）と、`DEFAULT` の残高 × `default_penalty_weight`（既定 1.0。#389）の合計です。
- 融資を却下した場合、`bonus` は 0 です。

## 状態遷移（preview と発行）

- `preview_loan(ledger, candidate, policy, ply, base_value)`: 判定だけを返し、台帳を変えません。候補の手が複数あっても、台帳は一切変わりません。
- `issue_loan(...)`: `preview_loan` が承認した時だけ、新しい台帳を返します。元の台帳は変わりません。探索の枝ごとに台帳を複製し、実際に選ばれた手だけを発行する運用を前提にします（#378 の EpisodeState 規則）。
- `apply_repayment(ledger, ply, amount)`: 返済額を決定的な順に配分します。対象は `OPEN` と `DELINQUENT` の借金だけで、`DEFAULT` と `CLOSED` は返済を受けません（v1 の仕様）。順序は `interest_rate` の降順、次に `issued_ply` の昇順、次に `debt_id` の昇順です。各借金には必要返済額まで充当し、余りは次の借金へ回します。配分の合計は `amount` を超えません。
- 返済は、全額なら `CLOSED`（イベント `FULLY_REPAID`）、一部なら残高を更新します（イベント `PAYMENT`）。
- `advance_maturity(ledger, ply, policy)`: 満期を過ぎた借金を `DELINQUENT` にし、猶予を超えたものを `DEFAULT` にします（イベント `DELINQUENT` と `DEFAULT`）。

## 台帳と履歴（telemetry）

`DebtLedger` は、借金の一覧（`entries`）と、出来事の履歴（`events`）を持ちます。どちらも不変の tuple で、更新は新しい台帳を返します。イベントは `LOAN_ISSUED`、`PAYMENT`、`FULLY_REPAID`、`DELINQUENT`、`DEFAULT` の 5 種類です。各イベントは手数・借金の識別子・金額を持ちます。

## 上限（無限に借りない）

- 未返済の件数は `max_open_debts` 以下です（既定 8。#389）。
- 与信上限は `CreditLimit` で決まります。

## v1 でまだ作らないもの（残り）

次は後続の Issue または後続の作業で扱います。v1 では作りません（代わりに仮の値も置きません）。

- 将棋の探索への接続（SearchEvidence からの返済見込み抽出、Core adapter、Registry 登録）。#378、#382、#217 に従う。
- 借金の種類ごとの返済検出（RepaymentDetector、盤面の変化から返済を認識する処理）。
- 借り換え（REFINANCED）と借金スパイラルの検出（DEBT_SPIRAL）。
- 配分の別の規則（v1 は利率の高い順のみ）。
- Pure/Reference 版（`pure_*_v1` の登録）、GUI（Eggra Bank Dashboard）、dataset recipe、学習による予測器。
- Merry Slime（#16）の専門家としての利用、ベンチマーク（同一条件の Bank OFF との比較、CreditLimit の ablation）。

## 融資候補（LoanCandidate）

| フィールド          | 意味                                   |
| -------------- | ------------------------------------ |
| `debt_type`    | 借金の種類（DebtType）                      |
| `principal`    | 元本（0 以上。0 は `INVALID_PRINCIPAL` で却下） |
| `maturity_ply` | 満期の手数                                |
| `plan`         | 返済計画（RepaymentPlan）                  |
| `default_risk` | 不履行の危険度（0 から 1）                      |
| `stability`    | 局面の安定度（0 から 1）。与信上限に使う               |

## 試験

`tests/eggra_bank/eggra_bank_ledger_test.py`（標準ライブラリの unittest）で次を確かめます。

- 入力の検査（元本・満期・確からしさ・危険度の範囲）。
- 利息と必要返済額の計算（手計算の期待値）。
- 融資判定の各理由（件数上限・与信上限・信用度・危険度・承認）。
- `preview_loan` と `apply_repayment` が台帳を変えないこと。
- 返済配分が決定的で、合計が返済額を超えないこと。
- 全額返済の `CLOSED`、延滞の `DELINQUENT`、猶予超過の `DEFAULT`。
- `BankScore` の補正が上限と下限に収まること。

CTest 名は `eggra_bank_ledger_test` です。
