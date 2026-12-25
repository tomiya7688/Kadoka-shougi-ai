# 十字架のロザリオ（#388）保険評価 v1

- 目的: 候補手の後の事故と、事故後の復旧経路から「保険」の補償・保険料・補償外の尾部を求め、保険つきの評価で候補を選ぶ純粋な計算部品を定義します。
- 状態: v1 仕様（純粋部分・参照実装6件・GUI と unused insurance の判定関数を実装済み。探索・Core・対局評価・描画・保存への接続は未実装）
- 最終確認日: 2026-12-24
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
| RecoverySearchPolicy（復旧探索の候補順）                                | 候補順の部品のみ実装（`order_recovery_moves`）。AlphaBeta への接続は未実装（依存: AlphaBeta／SearchEvidence への探索方針の追加） | 探索の変更を伴うため                                     |
| 測定値の作成（復旧経路の確率・復旧後の評価の実測）                                     | 未実装（依存: 上の探索接続）                                   | 入力を作る処理のため                                     |
| CVaR 型の尾部集約（公式既定の集約）の alpha | 既定値のみ実装（`kDefaultCvarAlpha` = 0.1、#388 仮の値）。集約そのものは未実装（依存: 事故の分布の値。#308 の DistributionalValue） | 本 v1 は重み付き和だけを実装 |
| Pure / Reference 6件（#317 の manifest 形式）                        | 参照実装と manifest を実装（`pure_reference_value`）。Registry への登録は未実装（依存: Registry） | 登録口が無いため                                  |
| Insurance Reserve（局面をまたぐ保険資源）                                 | 未実装（依存: EpisodeState。v0 は局面由来のみ）                  | 本 v1 は局面のみで計算する                                |
| TurnContext での候補ごとの cache                                     | 未実装（依存: 統合版の TurnContext #378）                    | 統合の段階で行う                                       |
| Core adapter・Registry・固定条件対局での評価                              | 未実装（依存: #217 の Core・対局評価基盤）                       | 依頼の範囲外                                         |
| Insurance Dashboard（GUI）の判定 | 判定関数を実装（`insurance_effective`・`is_uninsured_accident`）。描画（Recovery Tree）は未実装（依存: #323） | 判定条件は下の「仕様不足の既定値」で決めた |
| dataset recipe と unused insurance ラベル | ラベルの判定関数を実装（`is_unused_insurance`）。保存は未実装（依存: league／self-play の再評価基盤） | 保存は学習の段階で行う |

## 構成

- `tools/insurance/include/kadoka/insurance/insurance_policy.hpp` と `src/insurance_policy.cpp`: 型、計算、予算、選択。
- `tests/insurance_policy_test.cpp`: 検証（CTest 名 `kadoka_insurance_policy_test`）。
- `tools/insurance/include/kadoka/insurance/pure_reference.hpp` と `src/pure_reference.cpp`: Pure / Reference の参照実装6件（`pure_recovery_value_v1` など）と manifest。統合版に頼らず式を独立に書き、統合版と突き合わせる。
- `tools/insurance/include/kadoka/insurance/recovery_search_policy.hpp` と `src/recovery_search_policy.cpp`: 復旧探索の候補手の優先順（KingEscape → ThreatRemoval → ExchangeSimplification → CounterCheck → RecaptureMaterialRecovery → Retreat）を決める純粋な部品。AlphaBeta への接続は含まない。
- `tests/insurance_reference_test.cpp`: 参照実装と統合版の一致、手計算の期待値、不正入力の拒否、復旧探索の優先順（CTest 名 `kadoka_insurance_reference_test`）。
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

## 仕様不足の既定値（#388 担当判断）

GUI の判定条件、unused insurance の判定条件、CVaR 型の alpha は、Issue #388 に値が無かったため既定値を決めました。いずれも `kadoka::insurance` の純粋関数で、Registry・Core・探索には接続していません。

| 項目 | 決めた既定値 | 関数・定数 | 決めた理由 | 退けた案 |
| --- | --- | --- | --- | --- |
| GUI「この手は保険が効いている」 | RecoveryValue が無保険の値より高いとき。RecoveryValue は生還した事故では max(crash, recovered)、それ以外では crash。無保険の値は全事故の crash（#388） | `insurance_effective` | 生還しても元より悪くなる事故で「効いている」と表示しないため。実際に得する分（生還の事故の質量×正の復旧幅）だけで判定する | 補償（coverage）> 0 だけで判定する案（復旧後が損でも効いて見えるため退けた）。保険料と尾部の減点を含む InsuredScore で比べる案（保険料の有無で表示が変わり、説明の式とずれるため退けた） |
| GUI「この事故だけ無保険」 | 質量が正で、生還の補償が無い事故（偽の保険を含む）。Recovery Tree の行ごとに判定する（#388） | `is_uninsured_accident` | 一行一事故の表に対応させるため。偽の保険も補償外として数える v1 の定義と一致させるため | 手単位で集計して判定する案（どの事故か分からなくなるため退けた）。偽の保険を別の表示にする案（尾部の定義が増えるため退けた） |
| GUI の表示形式 | Recovery Tree の一行一事故の表。列は #323 の項目（事故・質量・復旧幅・復旧経路・補償・無保険か） | 描画は未実装（依存: #323） | #323 の表示項目をそのまま列にすれば決める数が少ないため | 木構造の描画を v1 に含める案（描画部品が無く依存が増えるため退けた） |
| dataset「unused insurance」 | 保険の購入（生還する事故の質量が正のものが1件以上）があり、起きた事故が保険の事故の種類と一致しない局面。起きなかった局面を含む（#388） | `is_unused_insurance` | 「保険を買ったが、その事故は起きなかった」を表すため。別の事故が起きた場合も保険は使われていないため含める | 保険料が正なら購入とする案（補償の無い手も購入になるため退けた）。どの事故も起きなかった局面だけを対象とする案（別の事故で使われなかった局面を落とすため退けた） |
| CVaR 型の alpha | 0.1（#388 仮の値。最悪の10%の事故の質量を尾部とする） | `kDefaultCvarAlpha` | Issue 本文に alpha の値が無い。既定の尾部を広げすぎず、対局での比較で決めるまでの初期値にするため | 0.05 は尾部が狭く、危険な事故の質量を過小評価しやすいため退けた。0.2 は保険を買う手を減らしすぎるため退けた |

判定の確認は `kadoka_insurance_policy_test` の `test_judgements` で行います（保険が効く手・効かない手・復旧幅が負の下限内の復旧・尾部の該当・unused の判定・alpha の既定値）。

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

`kadoka_insurance_reference_test` が次を確かめます。

- 参照実装6件の機械名・manifest の一意性と、機械名から識別子への往復。
- 固定フィクスチャで、参照実装の補償・尾部・保険料・保険つき評価・多様性・復旧幅が統合版 `build_policy` と手計算の値に一致すること。
- 事故の無い候補で、保険つき評価が基準から保険料だけを引いた値になること。
- 経路の上限0、質量の超過、非有限の基準評価、未知の識別子を拒否すること。
- 復旧探索の優先順が仕様どおりで、同順位は生成順を保つこと。範囲外の手の種類を拒否すること。

## 仕様不足（#388）

Issue #388 の本文に値・式・接続先が無く、この v1 では決めていない点です。上の「仕様不足の既定値」は担当判断で置いた値であり、正式な仕様が出るまで確定とは扱いません。

- 生存の床（SurvivalFloor）の値: 本文に数値が無い。既存の `kSurvivalFloorCp` は仮の値（#388）。
- 尾部の集約（CVaR 型）の alpha: 本文に値が無い。`kDefaultCvarAlpha` = 0.1 は仮の値（#388）。
- λ（補償の重み）・μ（保険料の重み）・ν（補償外の重み）の値: 本文に数値が無い。既定値は仮（#388）。
- 復旧の確率（RecoveryProbability）の求め方: 復旧探索の結果から何で測るかが未定（#388）。
- 事故の質量（AccidentWeight）の求め方: 既存の SearchEvidence / Risk Search のどの値を使うかが未定（#388）。
- 保険料の内訳（ImmediateValueSacrifice・TempoCost・PassivePieceCost・OpportunityCost）の計算式: 本文に式が無い（#388）。
- 復旧探索の深さ R（shallow bounded）の値: 本文に数値が無い（#388）。
- PolicyConfidence の算出方法と、低信頼の補償の割引率: 本文に式が無い（#388）。
- RecoverySearchPolicy を既存 AlphaBeta へ接続する口（関数の形・引数）: 本文に指定が無い（#388）。

依存先（未実装のまま残す部分）:

- #308 の分布の値（CVaR 型の尾部集約、AccidentWeight の分布）
- #317 の Registry への登録（Pure/Reference の登録）
- #323 の Insurance Dashboard（Recovery Tree の描画）
- #378 の SpecialtyObjective への接続（TurnContext の候補ごとの cache）
- league／self-play の再評価基盤（dataset recipe の保存）
- #16 メリースライム（expert の confidence による振り分け）

## 未決事項

- CVaR 型の alpha（0.1、#388 仮の値）と既定値（上の表）は、対局での比較（same-base Insurance OFF・recovery-depth ablation）で決める。それまでは #388 の初期値を使う。
- 尾部の集約は、v1 では重み付き和だけです。CVaR 型の集約は後続で、事故の分布の値が揃ってから加える。
- GUI（Insurance Dashboard）の判定条件は「仕様不足の既定値」で決めました（判定関数は実装済み）。Recovery Tree の描画は #323 の後続で行います。
- dataset recipe（保存する項目とラベル）の保存元は league／self-play の再評価基盤です。ラベル「unused insurance」の判定条件は「仕様不足の既定値」で決めました（判定関数は実装済み）。保存は再評価基盤の後で行います。
