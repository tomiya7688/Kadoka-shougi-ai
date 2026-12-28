# 再評価の共通部品 v1（ゲーム横断）

- 目的: 不確実性・Active Learning・Multi-engine Relabelingを、ゲームに依存しない共通部品として定めます。
- 状態: v1 仕様（共通の型・指標・信頼度adapter・将棋の既存APIへの接続は実装済み。各ゲームからの入力抽出と結果の蓄積は未実装）
- 親Issue: #205 / Issue: #212
- 最終確認日: 2026-12-28

> 要約: 再評価の依頼（ReevaluationRequest）と結果（ReevaluationResult）、信頼度根拠（ReevaluationEvidence）、優先度の計算境界（ReevaluationPriority）、ゲーム別の信頼度adapter境界（ConfidenceAdapter）を定めます。将棋の既存部品（Confidence Scorer、Priority Sampler、Relabeler）はそのまま使い、薄い接続で共通の形へ写します。Tetrisの得点・Mahjongの確率と隠れ情報は、ゲーム型に依存しない数値入力のadapterで信頼度の意味を定義します。ゲーム状態からその数値を作る処理は #208 の Game Adapter 契約に依存します。

## 目的と範囲

Kadoka Best で設計している confidence・uncertainty・再評価を、5ゲームへ横展開できる部品に切り出します。対象は次の通りです。

- ensemble disagreement
- uncertainty sampling
- hard-example mining
- source-rating weighting
- random audit of high-confidence samples
- multi-engine / model relabeling
- replay + relabel

ゲーム差は、信頼度adapterで吸収します。勝敗以外のscoreを持つTetris、確率と隠れ情報を持つMahjongでも、confidenceの意味を各adapterで定義します。

## 共通の型

実装: `tools/reevaluation/include/kadoka/reevaluation/reevaluation.hpp`（ライブラリ `kadoka_reevaluation`、ゲーム依存なし）

| 型                      | 役割                                                            |
| ---------------------- | ------------------------------------------------------------- |
| `SampleKey`            | game・dataset_id・dataset_revision・sample_id で元サンプルを一意に指す       |
| `ReevaluationEvidence` | confidence・uncertainty・engine_disagreement・evidence_count を持つ |
| `ReevaluationRequest`  | 対象の SampleKey、根拠、priority、評価器ID（1件以上、重複不可）                    |
| `ReevaluationResult`   | 元の SampleKey、状態、成功・失敗した評価器ID、依頼全体の error                      |
| `ReevaluationStatus`   | completed（全成功）、partial（一部失敗）、failed（全失敗または依頼の無効）              |

検証は `validate_sample_key`、`validate_evidence`、`validate_request` が行い、違反は `std::invalid_argument` で拒否します。

### 根拠の契約

- confidence と uncertainty は有限な [0, 1] 内で、和が 1 に対して 1e-12 以内です。
- engine_disagreement は提供された場合のみ有限な [0, 1] 内です。
- evidence_count は 1 以上です。
- priority は有限な [0, 1] 内です。

元データ（SampleKey の指す元サンプル）は変更しません。結果は元サンプルへの追記情報として扱います。

## 優先度の計算I/F

`ReevaluationPriority::priority(evidence)` は、根拠から 0 から 1 の優先度を返す差し替え境界です。

v1 の実装は `WeightedReevaluationPriority` です。

```text
priority = (w_u * uncertainty + w_d * engine_disagreement) / (w_u + w_d)
```

- 既定の重みは w_u = 0.5、w_d = 0.5 です。信頼度の集約（[Confidence Scorer v1](CONFIDENCE_SCORER_V1.md)）が根拠を等重みで平均する方針と揃えました。
- engine_disagreement が未提供なら 0 として扱います。これは [Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md) の「未提供なら0」と同じ扱いです。
- 重みは有限かつ 0 以上で、和は有限な正の値でなければなりません。

Priority Sampler v1 は、低信頼・中信頼・高信頼監査の帯と抽選券で再評価対象を選びます。本 I/F の priority は、難例選択の並び替え用スコアに使います。両者の抽選の統合は未実装です（依存: #214 の比較結果による重みの決定）。

## ゲーム別の信頼度adapter

`ConfidenceAdapter<Sample>::adapt(sample)` は、ゲーム固有の入力を ReevaluationEvidence へ変換します。

| ゲーム                      | adapter                            | 信頼度の意味                     | 状態                                |
| ------------------------ | ---------------------------------- | -------------------------- | --------------------------------- |
| 将棋                       | `ShogiConfidenceAdapter`           | Confidence Scorer v1 の根拠平均 | 実装済み                              |
| Chess / Othello / Tetris | `ScoreMarginConfidenceAdapter`     | (最善 - 次点) / (最善 - 最悪)      | adapterは実装済み。得点の抽出は #208 に依存      |
| Mahjong                  | `DeterminizationConfidenceAdapter` | (一致数 + 1) / (想定局面数 + 2)    | adapterは実装済み。隠れ情報の想定と集計は #208 に依存 |

得点差の割合は単位に依存しないため、Tetrisの得点や石差にも使えます。全候補が同点（候補が1件の場合を含む）なら信頼度0です。候補が2件だけの場合は、差があれば信頼度1になります。想定局面の割合は、標本が少ないと0.5へ寄ります。

採用しなかった案は次の通りです。

- 得点差を `gap / (gap + 尺度)` にする案: ゲームごとの尺度という仮の定数が必要です。
- Mahjongで一致数をそのまま割る案: 1局面の一致で信頼度1になります。
- Wilson下限を使う案: 信頼水準という定数が必要です。

将棋adapterは、既存の `DefaultConfidenceScorer` で信頼度を計算し、engine_disagreement と根拠数を共通の形へ写します。出典ratingは信頼度へ加算せず、根拠にも含めません（[Confidence Scorer v1](CONFIDENCE_SCORER_V1.md) の契約どおりです）。

## Active Learning の指標

実装: `tools/reevaluation/include/kadoka/reevaluation/active_learning.hpp`

| 対象                                         | 部品                         | 定義                                                                                        |
| ------------------------------------------ | -------------------------- | ----------------------------------------------------------------------------------------- |
| ensemble disagreement                      | `action_disagreement`      | 行動が異なる評価器の組の割合（2件以上）                                                                      |
| source-rating weighting                    | `source_rating_weight`     | `1 / (1 + 10^((基準 - 出典) / 400))`。尺度400はEloの慣例です                                           |
| hard-example mining                        | `select_hard_examples`     | priorityの降順、同点はSampleKeyの昇順で決定論的に選びます                                                     |
| uncertainty sampling / 高信頼の無作為監査           | 既存の Priority Sampler v1    | 将棋の型を使います。他ゲーム向けの型の一般化は #208 に依存します                                                       |
| multi-engine relabeling / replay + relabel | `shogi_relabel_bridge.hpp` | 保存済みサンプル（`RelabelSource`）を `SampleKey` に、`RelabelRecord` を `ReevaluationResult` と不一致へ写します |

不一致は、多数派の占有率（全員が異なっても1にならない）と評価値の分散（評価器やゲームで単位が異なる）を退け、組の割合にしました。rating重みは、母集団の最小・最大で線形化する案を、母集団の変化で値が変わるため退けました。出典ratingは信頼度へ加算せず、学習時のサンプル重みとしてだけ使います。

`to_reevaluation_result` は、全評価の成功を completed、一部失敗を partial、成功0件を failed にします。

## 既存部品との関係

- [Confidence Scorer v1](CONFIDENCE_SCORER_V1.md): 将棋の信頼度計算に使います。変更していません。
- [再評価 Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md): 将棋の抽選に使います。本書の優先度I/Fとの抽選の統合は未実装です（依存: #214）。
- [Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md): 将棋の複数評価を行います。RelabelRecord は将棋固有の型のままです。RelabelRecord から ReevaluationResult への変換は実装済みです。逆方向は、共通型が局面と探索結果を持たないため定義しません。
- [再評価バッチ実行 v1](RELABEL_BATCH_V1.md): queue と予算の契約はそのまま使います。

## 学習・経験からの調整

重み（既定 0.5・0.5）は v1 では固定です。経験や結果に基づいて重みを調整する仕組みは未実装です（依存: #214 の結果schema。再評価後のラベル変化を集計します）。重みを変える場合は、形式の変化として本書と検査を同時に更新します。

## 未実装（依存）

- 各ゲームの状態・得点・隠れ情報からadapter入力を作る処理（未実装（依存: #208））
- Priority Sampler の他ゲーム向け一般化（未実装（依存: #208））
- Priority Sampler と本書の優先度I/Fの抽選の統合（未実装（依存: #214））
- 評価結果の蓄積と、経験からの重み調整（未実装（依存: #214））

## 検証

`kadoka_reevaluation_test` は次を確認します。

- 依頼の検証（空の識別子、評価器の0件・重複・空文字、範囲外・非整合の根拠、priorityの範囲）が拒否されること
- 重み付き優先度の既定値・指定重み・不一致の未提供時の値、無効な重みの拒否
- 将棋adapterが、正規化値（RD 350 → 0.5、depth 8 → 0.5、disagreement 0.25 → 0.75）を平均し、補数と根拠数3を返すこと、出典ratingだけの入力を拒否すること

`kadoka_active_learning_test` は、不一致、rating重み、難例選択の順序と重複拒否、2つのadapterの値と不正入力、relabel結果の変換を確認します。
