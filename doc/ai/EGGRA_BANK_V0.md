# エッグラ銀行 v0 設計

- 目的: 現在の損を「借金」として帳簿に記録し、返済計画で採算を取る判断の純粋部分（正規化・利息・信用度・融資承認・銀行評価・帳簿の発行と返済充当）を定める。
- 状態: v0 純粋部分の実装（Issue #389 の一部）。Core 接続、返済の検出、貸倒れ予測、対局・GUI 連携は未実装（下の未解決事項）。
- 最終確認日: 2026-12-23
- 関連文書: [メタルスライムのロム v0](ROM_DISENGAGEMENT_V0.md)、[鳴（Promotion 特化 AI）v1](MEI_PROMOTION_V1.md)

## 要約

エッグラ銀行は、即時の損を借金として発行し、返済計画の信用度が閾値を超える時だけ一時的な損を受け入れる公式 AI の設計です。借金は元本・利率・期限・残高を持ち、利息は経過手数から毎回計算します。返済は発行の古い借金から順に充当し、二重計上しません。

## 範囲

- 対象: `tools/eggra_bank`（ライブラリ `kadoka_shogi_eggra_bank`、試験 `kadoka_eggra_bank_test`）、`tests/eggra_bank_test.cpp`。
- 依存: Core・NN・対局に依存しません（純粋な数値計算と状態遷移だけ）。
- 実装済み（v0）:
  - 損の正規化（`normalize_principal`、種類ごとの係数）
  - 利率と必要返済額（`interest_rate_for`、`required_repayment`: `principal * (1 + rate * elapsed)`）
  - 信用度（`credit_score`: `confidence * expected / required` を 0 から 1 へ丸める）
  - 融資承認（`approve_loan`: 信用度と貸倒れ危険の閾値）
  - 銀行評価（`bank_score`: 基礎評価に、融資利益を `tolerance_bonus_cap` で丸めた加点を足し、既存借金の減点と貸倒れ危険を引く）
  - 帳簿（`DebtLedger`）: 発行（上限検査つき）、残高の利息加算、古い順の返済充当、Open・Delinquent・Closed・Default の遷移、単調増加の時刻

## 構成

```mermaid
flowchart LR
  Loss[即時の損] --> Norm[normalize_principal]
  Plan[RepaymentPlan] --> Credit[credit_score]
  Norm --> Req[required_repayment]
  Req --> Credit
  Credit --> Appr[approve_loan]
  Appr --> Issue[DebtLedger::issue]
  Issue --> Ledger[(帳簿)]
  Gain[返済の利得] --> Alloc[allocate_repayment]
  Alloc --> Ledger
  Ledger --> Score[bank_score]
```

## 不変条件

- 候補の試算は帳簿をコピーして行い、本帳簿を変更しません（`DebtLedger` は値型）。
- 返済予定額は基礎評価に二重計上しません。返済計画は融資の承認（信用度）にだけ使います。
- 完済（残高 0）の借金は Closed になり、以後は変化しません。Default は完済済みの借金には設定できません。
- 時刻は単調増加だけ受け付けます。過去の手数を指定すると例外になります。
- 未完了（Open・Delinquent）の借金の数は `max_open_debts` 以下、残高の合計は `credit_limit` 以下です。

## 未解決事項（後続単位・#389）

- Core 接続: 盤面遷移から返済（駒の取り返し・主導権の回復・玉の囲いの復旧）を検出する RepaymentDetector。候補の探索からの RepaymentPlan の作成。
- 貸倒れ危険と信用度の学習: NN による RepaymentPredictor、DefaultRiskPredictor、MaturityPredictor（データ化の仕様のみ）。
- 数値の調整: 種類ごとの係数・利率、`credit_limit`、`min_credit`、`max_default_risk`、`tolerance_bonus_cap` は調整前の既定値であり、対局による実測で決めます（#389）。
- 公式 AI の登録、GUI（Eggra Bank Dashboard）、対局でのベンチマーク。
