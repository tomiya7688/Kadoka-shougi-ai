# 再評価の共通部品 v1（ゲーム横断）

- 目的: 不確実性・Active Learning・Multi-engine Relabelingを、ゲームに依存しない共通部品として定めます。
- 状態: v1 仕様（共通の型・優先度・5ゲームのadapterは実装済み。実ゲームの出力との接続は #208 待ち）
- 親Issue: #205 / Issue: #212
- 最終確認日: 2026-12-28

> 要約: 再評価の依頼（ReevaluationRequest）と結果（ReevaluationResult）、信頼度根拠（ReevaluationEvidence）、優先度の計算境界（ReevaluationPriority）、ゲーム別の信頼度adapter境界（ConfidenceAdapter）を定めます。将棋の既存部品（Confidence Scorer、Priority Sampler、Relabeler）はそのまま使い、将棋adapterで共通の形へ接続します。chess・othello・Tetris・Mahjongのadapterは、本書で入力型と信頼度の意味を定義して実装します。実ゲームの出力から入力型を組み立てる接続だけは未接続です（依存: #208）。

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

Priority Sampler v1 は、低信頼・中信頼・高信頼監査の帯と抽選券で再評価対象を選びます。本 I/F の priority は、帯を決める前の単一の並び替え用スコアとして使えます。両者の統合は未実装です（依存: #212 抽選に使う重みの実データによる調整）。

## ゲーム別の信頼度adapter

`ConfidenceAdapter<Sample>::adapt(sample)` は、ゲーム固有の入力を ReevaluationEvidence へ変換します。

| ゲーム | adapter（入力型） | 信頼度の根拠（提供されたものを等重みで平均） |
| --- | --- | --- |
| 将棋 | `ShogiConfidenceAdapter`（`ConfidenceInputs`） | [Confidence Scorer v1](CONFIDENCE_SCORER_V1.md) のとおり |
| chess | `ChessConfidenceAdapter`（`PerfectInformationInputs`） | 最善手と次善手の勝率差、到達深さ/基準深さ、1 - 不一致。詰み・終盤表で証明済みなら1 |
| othello | `OthelloConfidenceAdapter`（同上） | chessと同じ。終盤完全読み済みなら1 |
| Tetris | `TetrisConfidenceAdapter`（`TetrisConfidenceInputs`） | 1 - min(1, rollout得点の母標準偏差/score_scale)、min(1, 配置の得点差/score_scale)、1 - 不一致 |
| Mahjong | `MahjongConfidenceAdapter`（`MahjongConfidenceInputs`） | 1 - 行動分布の正規化エントロピー、隠れ情報サンプルで行動が最善のままだった割合、1 - 不一致 |

chess・othelloは計算が同じため、1つの実装（`PerfectInformationConfidenceAdapter`）の別名です。4ゲーム分は `game_confidence_adapters.hpp`（ライブラリ `kadoka_reevaluation`）にあります。

根拠が0件の入力は拒否します。`evidence_count` は平均に使った根拠の数で、証明済みの場合は1です。証明済みでも不一致は残すため、評価器が食い違えば優先度が上がります。

### 信頼度の意味と選定理由

v1 の confidence は「再評価しても選んだ手が変わりにくい度合い」です。校正済みの正解確率ではなく、異なるゲームの値を直接比較しません。

- 共通の入力型に揃える案は退けました。探索深さ、得点、行動分布は意味が異なり、将棋の正規化定数を他ゲームへ流用することになるためです。
- Tetrisは得点に上限がないため、尺度 `score_scale` で割ります。尺度と基準深さ `reference_depth` はモードや評価器で変わるため、既定値を置かず呼び出し側が指定します。得点の絶対値は「高得点なら確か」とは言えないため根拠にしません。
- Mahjongの和了率などの結果の確率は根拠にしません。50%と正しく見積もれた状態は、判断が不確かな状態とは異なるためです。
- Mahjongの隠れ牌の割合で一律に下げる案は退けました。再評価で減らせない不確かさに予算を使うためです。代わりに、隠れ情報の違いが行動の選択を変えるかを見ます。

将棋adapterは、既存の `DefaultConfidenceScorer` で信頼度を計算し、engine_disagreement と根拠数を共通の形へ写します。出典ratingは信頼度へ加算せず、根拠にも含めません（[Confidence Scorer v1](CONFIDENCE_SCORER_V1.md) の契約どおりです）。

## 既存部品との関係

- [Confidence Scorer v1](CONFIDENCE_SCORER_V1.md): 将棋の信頼度計算に使います。変更していません。
- [再評価 Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md): 将棋の抽選に使います。本書の優先度I/Fとの統合は未実装です（依存: #212 重みの調整方法）。
- [Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md): 将棋の複数評価を行います。RelabelRecord は将棋固有の型のままです。ReevaluationResult との相互変換は未実装です（依存: #212 両型の利用箇所の整理）。
- [再評価バッチ実行 v1](RELABEL_BATCH_V1.md): queue と予算の契約はそのまま使います。

## 学習・経験からの調整

重み（既定 0.5・0.5）は v1 では固定です。経験や結果に基づいて重みを調整する仕組みは未実装です（依存: #212 ReevaluationResult の蓄積と、再評価後のラベル変化を集計する評価指標）。重みを変える場合は、形式の変化として本書と検査を同時に更新します。

## 未接続と未実装（依存）

- 実ゲームの出力から各入力型を組み立てる処理は未接続です（依存: #208 の Game Adapter 契約）。
- Priority Sampler と本書の優先度I/Fの統合（未実装（依存: #212 重みの調整方法））
- RelabelRecord と ReevaluationResult の相互変換（未実装（依存: #212 両型の利用箇所の整理））
- 評価結果の蓄積と、経験からの重み調整（未実装（依存: #212 結果の保存先の設計））

## 検証

`kadoka_reevaluation_test` は次を確認します。

- 依頼の検証（空の識別子、評価器の0件・重複・空文字、範囲外・非整合の根拠、priorityの範囲）が拒否されること
- 重み付き優先度の既定値・指定重み・不一致の未提供時の値、無効な重みの拒否
- 将棋adapterが、正規化値（RD 350 → 0.5、depth 8 → 0.5、disagreement 0.25 → 0.75）を平均し、補数と根拠数3を返すこと、出典ratingだけの入力を拒否すること
- chess・othelloの平均と証明済みの扱い、Tetrisの得点の正規化、Mahjongの行動分布と安定性の平均、各adapterの根拠なし・範囲外の拒否
