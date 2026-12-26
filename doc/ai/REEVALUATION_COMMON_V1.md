# 再評価の共通部品 v1（ゲーム横断）

- 目的: 不確実性・Active Learning・Multi-engine Relabelingを、ゲームに依存しない共通部品として定めます。
- 状態: v1 仕様（共通の型・優先度・将棋adapterは実装済み。他ゲームのadapterと結果の蓄積は未実装）
- 親Issue: #205 / Issue: #212
- 最終確認日: 2026-12-23

> 要約: 再評価の依頼（ReevaluationRequest）と結果（ReevaluationResult）、信頼度根拠（ReevaluationEvidence）、優先度の計算境界（ReevaluationPriority）、ゲーム別の信頼度adapter境界（ConfidenceAdapter）を定めます。将棋の既存部品（Confidence Scorer、Priority Sampler、Relabeler）はそのまま使い、将棋adapterで共通の形へ接続します。Tetrisの得点・Mahjongの確率と隠れ情報のadapterは、各ゲームの実装に依存するため未実装です。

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

| 型 | 役割 |
| --- | --- |
| `SampleKey` | game・dataset_id・dataset_revision・sample_id で元サンプルを一意に指す |
| `ReevaluationEvidence` | confidence・uncertainty・engine_disagreement・evidence_count を持つ |
| `ReevaluationRequest` | 対象の SampleKey、根拠、priority、評価器ID（1件以上、重複不可） |
| `ReevaluationResult` | 元の SampleKey、状態、成功・失敗した評価器ID、依頼全体の error |
| `ReevaluationStatus` | completed（全成功）、partial（一部失敗）、failed（全失敗または依頼の無効） |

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

Priority Sampler v1 は、低信頼・中信頼・高信頼監査の帯と抽選券で再評価対象を選びます。本 I/F の priority は、帯を決める前の単一の並び替え用スコアとして使えます。両者の統合は未実装です（依存: 抽選に使う重みの実データによる調整）。

## ゲーム別の信頼度adapter

`ConfidenceAdapter<Sample>::adapt(sample)` は、ゲーム固有の入力を ReevaluationEvidence へ変換します。

| ゲーム | adapter | 状態 |
| --- | --- | --- |
| 将棋 | `ShogiConfidenceAdapter`（入力は `ConfidenceInputs`） | 実装済み（`kadoka_shogi_reevaluation_adapter`） |
| Tetris | 得点（score）を根拠にするadapter | 未実装（依存: 番号未確認。Kadoka Tetris AI 側のゲーム状態と得点の入力定義） |
| Mahjong | 確率と隠れ情報を根拠にするadapter | 未実装（依存: 番号未確認。麻雀ゲームの実装と、隠れ情報を含む入力の定義） |

将棋adapterは、既存の `DefaultConfidenceScorer` で信頼度を計算し、engine_disagreement と根拠数を共通の形へ写します。出典ratingは信頼度へ加算せず、根拠にも含めません（[Confidence Scorer v1](CONFIDENCE_SCORER_V1.md) の契約どおりです）。

## 既存部品との関係

- [Confidence Scorer v1](CONFIDENCE_SCORER_V1.md): 将棋の信頼度計算に使います。変更していません。
- [再評価 Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md): 将棋の抽選に使います。本書の優先度I/Fとの統合は未実装です。
- [Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md): 将棋の複数評価を行います。RelabelRecord は将棋固有の型のままです。ReevaluationResult との相互変換は未実装です。
- [再評価バッチ実行 v1](RELABEL_BATCH_V1.md): queue と予算の契約はそのまま使います。

## 学習・経験からの調整

重み（既定 0.5・0.5）は v1 では固定です。経験や結果に基づいて重みを調整する仕組みは未実装です（依存: ReevaluationResult の蓄積と、再評価後のラベル変化を集計する評価指標）。重みを変える場合は、形式の変化として本書と検査を同時に更新します。

## 未実装（依存）

- Tetris・Mahjong の信頼度adapter（未実装（依存: 番号未確認。各ゲームの入力定義））
- Priority Sampler と本書の優先度I/Fの統合（未実装（依存: 番号未確認。重みの調整方法））
- RelabelRecord と ReevaluationResult の相互変換（未実装（依存: 番号未確認。両型の利用箇所の整理））
- 評価結果の蓄積と、経験からの重み調整（未実装（依存: 番号未確認。結果の保存先の設計））

## 検証

`kadoka_reevaluation_test` は次を確認します。

- 依頼の検証（空の識別子、評価器の0件・重複・空文字、範囲外・非整合の根拠、priorityの範囲）が拒否されること
- 重み付き優先度の既定値・指定重み・不一致の未提供時の値、無効な重みの拒否
- 将棋adapterが、正規化値（RD 350 → 0.5、depth 8 → 0.5、disagreement 0.25 → 0.75）を平均し、補数と根拠数3を返すこと、出典ratingだけの入力を拒否すること
