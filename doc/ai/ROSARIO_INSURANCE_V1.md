# 十字架のロザリオ（#388）保険評価 v1

- 目的: 候補手の後の事故と、事故後の復旧経路から「保険」の補償・保険料・補償外の尾部を求め、保険つきの評価で候補を選ぶ純粋な計算部品を定義します。
- 状態: v1 仕様（純粋部分を実装済み。探索・Core・対局評価への接続は未実装）
- 最終確認日: 2026-12-23
- 関連: [十字架のロザリオの Issue #388 の対応状況](../ai_catalog/ISSUES_428-357.md)、[逃げ恥 Courage ablation v1](FEAR_LAB_V1.md)、[Risk Search 戦略](../training/RISK_SEARCH_STRATEGY_V1.md)

## 要約

候補手ごとに、事故（AccidentType）の確率の質量、事故直後と復旧後の評価、復旧の確率、復旧経路の種類を測定値として受け取ります。生還の下限を満たす復旧が、経路の種類の多様性と確からしさを伴って残るほど補償が増えます。補償の無い事故の質量は補償外の尾部として減点し、保険料も引きます。計算は `kadoka::insurance`（`tools/insurance`）の純粋な関数で行い、探索や Core には依存しません。

## 対象と対象外

| 項目                                                            | 扱い                                                | 根拠                                             |
| ------------------------------------------------------------- | ------------------------------------------------- | ---------------------------------------------- |
| AccidentType（v0 の8種）と RecoveryCategory（8種）                    | 実装                                                | Issue #388 の v0 AccidentType・RecoveryResources |
| RecoveryGain・RecoveryDiversity・Coverage・Premium・UninsuredTail | 実装（測定値を入力とする計算）                                   | Issue #388 の式                                  |
| InsuredScore（λ・μ・ν の加点と減点）                                    | 実装（重みは設定化し、初期値は #388 に明記）                         | Issue #388 の式、初期値の桁は既存実装に合わせる                  |
| False Insurance（偽の保険）の検出と PolicyConfidence による割引              | 実装                                                | Issue #388 の False Insurance                   |
| bounded top-N/K budget と切り捨て分の補償外計上                           | 実装                                                | Issue #388 の v0 algorithm                      |
| deterministic fixtures（逃走路消失・偽の反撃・複数事故）                       | 実装（テスト）                                           | Issue #388 の fixture                           |
| AccidentSet from existing search                              | 未実装（依存: 既存探索の SearchEvidence・Risk Search の応手列の接続） | 探索由来の入力を作る部分                                   |
| RecoverySearchPolicy（復旧探索の候補順）                                | 未実装（依存: AlphaBeta／SearchEvidence への探索方針の追加）       | 探索の変更を伴うため                                     |
| 測定値の作成（復旧経路の確率・復旧後の評価の実測）                                     | 未実装（依存: 上の探索接続）                                   | 入力を作る処理のため                                     |
| CVaR 型の尾部集約（公式既定の集約）                                          | 未実装（依存: 事故の分布の値。#308 の DistributionalValue）       | 本 v1 は重み付き和だけを実装                               |
| Pure / Reference 6件の登録（#317 の manifest）                       | 未実装（依存: Registry・#317 の manifest 書式）              | 参照実装の登録口が無いため                                  |
| Insurance Reserve（局面をまたぐ保険資源）                                 | 未実装（依存: EpisodeState。v0 は局面由来のみ）                  | 本 v1 は局面のみで計算する                                |
| TurnContext での候補ごとの cache                                     | 未実装（依存: 統合版の TurnContext #378）                    | 統合の段階で行う                                       |
| Core adapter・Registry・固定条件対局での評価                              | 未実装（依存: #217 の Core・対局評価基盤）                       | 依頼の範囲外                                         |
| Insurance Dashboard（GUI）                                      | 未実装（依存: #323）                                     | GUI は後続                                        |
| dataset recipe（自己棋譜からの保存）                                     | 未実装（依存: league／self-play の再評価基盤）                  | 学習の段階で行う                                       |

## 構成

- `tools/insurance/include/kadoka/insurance/insurance_policy.hpp` と `src/insurance_policy.cpp`: 型、計算、予算、選択。
- `tests/insurance_policy_test.cpp`: 検証（CTest 名 `kadoka_insurance_policy_test`）。
- `CMakeLists.txt`: ライブラリ `kadoka_shogi_insurance` とテストの追記のみ。依存は標準ライブラリだけです。

## 入力と計算

事故ごとの測定値（AccidentScenario）:

- `accident_weight`（事故の確率の質量、[0,1]。候補手の全事故と切り捨て分の合計は1以下）
- `crash_value`（事故直後の評価、cp）、`recovered_value`（浅い復旧探索の後の最終評価、cp）
- `recovery_probability`（復旧できる確率、[0,1]）、`confidence`（測定の確からしさ、[0,1]）
- `routes`（復旧経路の列。種類と成功確率）

計算の式:

```text
RecoveryGain    = recovered_value - crash_value              （報告用。評価には直接入れない）
Diversity       = 確率が正の経路の種類の数（先頭 max_routes 件）/ max_routes
insured         = Diversity > 0 かつ recovery_probability > 0 かつ recovered_value >= SurvivalFloor
false_insurance = Diversity > 0 かつ recovered_value < SurvivalFloor
Coverage(omega) = insured ? confidence * recovery_probability * clamp(recovered_value / 1000, 0, 1) * Diversity : 0
InsuranceCoverage  = sum_omega accident_weight(omega) * Coverage(omega)
UninsuredTail      = sum_{not insured} accident_weight + dropped_weight
PremiumTotal       = immediate_value_sacrifice + tempo_cost + passive_piece_cost + opportunity_cost
InsuredScore       = PrimaryValue + coverage_bonus_cp * InsuranceCoverage
                     - premium_weight * PremiumTotal - uninsured_tail_penalty_cp * UninsuredTail
```

- 偽の保険（False Insurance）は、経路が見えても生還の下限を下回る復旧です。補償は0にし、補償外として数えます。
- 経路が無い事故（逃走路消失など）は補償0で、補償外になります。

## 既定値（#388 初期値）

仕様が固まっていない数値は、既存の類似実装の桁に合わせました。すべて `InsuranceWeights` と `InsuranceBudget` で変えられます。

| 名前                          | 値       | 根拠                                                    |
| --------------------------- | ------- | ----------------------------------------------------- |
| `kBaseScaleCp`              | 1000.0  | 既存の `specialty::kBaseScaleCp`（1000cp = 1.0）と同じ桁。#388  |
| `kSurvivalFloorCp`          | -1000.0 | 1単位の損失までを生還の範囲とする。大事故の復旧幅だけで得をさせない床。#388              |
| `kDefaultMaxRecoveryRoutes` | 4       | Issue 本文の max_recovery_routes = 4。#388                |
| `coverage_bonus_cp`         | 200.0   | 補償の最大（1.0）を基準評価の0.2単位の加点にする。既存の Fear の重み 0.5 とは別。#388 |
| `premium_weight`            | 1.0     | 保険料は既に cp 単位のため1倍。#388                                |
| `uninsured_tail_penalty_cp` | 1000.0  | 補償外の質量の全部を1単位の減点にする。尾部を最重要指標とする Issue の方針に従う。#388     |
| `root_top_n`                | 8       | Issue 本文の root_top_n \<= 8。#388                       |
| `accident_top_k`            | 4       | Issue 本文の accident_top_k \<= 4。#388                   |

## 予算と安全側の扱い

- `apply_budget` は基準評価の高い順に安定して並べ、上位 `root_top_n` 件を残します。
- 各候補の事故は質量の大きい順に上位 `accident_top_k` 件を残し、切り捨てた質量を `dropped_weight` へ足します。切り捨て分は補償外として数えるため、予算を使っても危険を過小評価しません。
- 復旧経路は `max_recovery_routes` 件まで数えます。

## 検証

`kadoka_insurance_policy_test` が次を確かめます。

- 復旧幅、経路の種類の多様性（同種の重複・確率0の経路・上限）。
- 逃走路消失（経路なし）が補償外になり、偽の保険としない。
- 偽の反撃（経路はあるが生還の下限未満）が偽の保険になり、補償0で補償外になる。
- 複数事故の補償と補償外の質量、InsuredScore の式どおりの値。
- 保険料の合計と、負の保険料・質量の超過・非有限の値の拒否。
- 予算による候補と事故の切り詰め、切り捨て分の補償外計上、件数0の拒否。
- 保険がある攻めの候補を選ぶこと、無保険の尾部を減点して安全な候補を選ぶこと、空と同点の扱い。

## 未決事項

- 既定値（上の表）は、対局での比較（same-base Insurance OFF・recovery-depth ablation）で決める。それまでは #388 の初期値を使う。
- 尾部の集約は、v1 では重み付き和だけです。CVaR 型の集約は後続で、事故の分布の値が揃ってから加える。
