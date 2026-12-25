# 再評価の共通部品 v1（ゲーム横断）

- 目的: 不確実性・Active Learning・Multi-engine Relabelingを、ゲームに依存しない共通部品として定めます。
- 状態: v1 仕様（共通の型・優先度・将棋adapter・勝敗以外の得点と確率分布の汎用adapterは実装済み。盤面からの入力抽出と結果の蓄積は未実装）
- 親Issue: #205 / Issue: #212
- 最終確認日: 2026-12-24

> 要約: 再評価の依頼（ReevaluationRequest）と結果（ReevaluationResult）、信頼度根拠（ReevaluationEvidence）、優先度の計算境界（ReevaluationPriority）、ゲーム別の信頼度adapter境界（ConfidenceAdapter）を定めます。将棋の既存部品（Confidence Scorer、Priority Sampler、Relabeler）はそのまま使い、将棋adapterで共通の形へ接続します。Tetrisの得点差とMahjongの確率分布は、ゲーム非依存の数値入力を受けるadapterを実装しました。盤面や隠れ情報から入力を作る部分は、各ゲームの特徴量（#217）に依存するため未実装です。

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
| Tetris（勝敗以外の得点） | `ScoreMarginConfidenceAdapter`（入力は `ScoreMarginConfidenceInputs`） | 数値入力の変換は実装済み（`kadoka_reevaluation`）。盤面から得点入力を作る部分は未実装（依存: #217） |
| Mahjong（確率と隠れ情報） | `ProbabilityConfidenceAdapter`（入力は `ProbabilityConfidenceInputs`） | 分布からの変換は実装済み（`kadoka_reevaluation`）。隠れ情報から分布を作る部分は未実装（依存: #217と麻雀の隠れ情報の定義） |

将棋adapterは、既存の `DefaultConfidenceScorer` で信頼度を計算し、engine_disagreement と根拠数を共通の形へ写します。出典ratingは信頼度へ加算せず、根拠にも含めません（[Confidence Scorer v1](CONFIDENCE_SCORER_V1.md) の契約どおりです）。

### Tetris向け: 得点差adapter（ScoreMarginConfidenceAdapter）

- 信頼度 = |best − runner_up| / (|best − runner_up| + margin_scale) です。差0で0、差が尺度と等しければ0.5、差が大きいほど1へ近づきます（[0, 1) に収まります）。
- margin_scale の既定値は 1.0 です。これは得点の単位が決まっていない段階の仮の値で、#212 に紐づけます。実際の得点単位が決まったら、ゲームごとに設定し直します。
- 根拠数は、差の根拠1件と、不一致が提供されていれば1件を加えた数です。

退けた案:
- 差を線形に [0, 1] へ切り詰める案: 尺度を超えた差が一律1になり、大きな差の順位を失うため退けました。
- 差の符号を使う案（best が runner_up を上回るときだけ信頼度を出す）: 次点が上回る場合も、どちらの候補に確信が持てないという点では同じ不確実性なので退けました。

### Mahjong向け: 確率分布adapter（ProbabilityConfidenceAdapter）

- 信頼度 = 1 − H(p) / ln K です。H は分布のエントロピー、K は要素数（2以上）です。一点集中で1、一様分布で0になります。
- 0の確率は寄与0として扱います（0 log 0 = 0）。
- 分布の和は 1 に対して 1e-9 以内、各要素は有限な [0, 1] 内でなければなりません。1e-9 は浮動小数点の和の誤差を許す数値上の許容値です。
- 根拠数は、分布1件と不一致（提供時）を加えた数です。

退けた案:
- 最大確率（1 − max p）を使う案: 2位以下の確率の広がりを捨てるため、隠れ状態が多いときの不確実性を過小評価するので退けました。
- ジニ不純度を使う案: 比較的近い性質を持ちますが、情報量の意味が明確なエントロピーを採りました。

## 既存部品との関係

- [Confidence Scorer v1](CONFIDENCE_SCORER_V1.md): 将棋の信頼度計算に使います。変更していません。
- [再評価 Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md): 将棋の抽選に使います。本書の優先度I/Fとの統合は未実装です。
- [Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md): 将棋の複数評価を行います。RelabelRecord は将棋固有の型のままです。ReevaluationResult との相互変換は未実装です。
- [再評価バッチ実行 v1](RELABEL_BATCH_V1.md): queue と予算の契約はそのまま使います。

## 学習・経験からの調整

重み（既定 0.5・0.5）は v1 では固定です。経験や結果に基づいて重みを調整する仕組みは未実装です（依存: ReevaluationResult の蓄積と、再評価後のラベル変化を集計する評価指標）。重みを変える場合は、形式の変化として本書と検査を同時に更新します。

## 未実装（依存）

- 盤面・隠れ情報から、Tetris の得点入力と Mahjong の確率分布を作る部分（依存: #217 の盤面特徴量と各ゲームの入力定義）
- Priority Sampler と本書の優先度I/Fの統合（依存: 重みの調整方法）
- RelabelRecord と ReevaluationResult の相互変換（依存: 両型の利用箇所の整理）
- 評価結果の蓄積と、経験からの重み調整（依存: 結果の保存先の設計）

## 作業の起点

- 選んだ枝: `claude/ai-issue-212-cont-1798025683`（#212 の遠隔枝のうち最も新しく、main より先行する枝。先行 2 コミットは共通型・優先度・adapter・試験・本書）。
- 理由: 同じ Issue の他の枝（nw29、w211n）より後に作られ、共通部品の実装と試験を最も多く含むため。
- 作業: この枝を worktree `cont/i212` に出し、origin/main を merge しました（すでに最新で差分なし）。

## 検証

`kadoka_reevaluation_test` は次を確認します。

- 依頼の検証（空の識別子、評価器の0件・重複・空文字、範囲外・非整合の根拠、priorityの範囲）が拒否されること
- 重み付き優先度の既定値・指定重み・不一致の未提供時の値、無効な重みの拒否
- 将棋adapterが、正規化値（RD 350 → 0.5、depth 8 → 0.5、disagreement 0.25 → 0.75）を平均し、補数と根拠数3を返すこと、出典ratingだけの入力を拒否すること
- 得点差adapterが、差0で0、差と尺度が等しいときに0.5、絶対値の差を使い、不正な尺度・得点・不一致を拒否すること
- 確率分布adapterが、一点集中で1、一様分布で0、0の確率を正しく扱い、要素不足・範囲外・和が1でない分布を拒否すること
- 境界値として、根拠の0と1、和の許容誤差1e-12の内外（1e-11は拒否）、不一致1.0の許容と1.0000001の拒否、優先度0と1の許容、優先度の計算が0と1を返すこと、得点の無限大の拒否、確率の0と1、和の許容誤差1e-9の内外（1e-8は拒否）を確認すること

## 完了条件との対応（#212）

Issue #212 の完了条件（共通の依頼・結果の案、priority計算I/F、ゲーム別confidence adapter の定義）に対する状態は次の通りです。

| 完了条件 | 状態 | 根拠 |
| --- | --- | --- |
| 共通 ReevaluationRequest / Result の案 | 済 | `reevaluation.hpp` の型と検証（上記「共通の型」） |
| priority 計算I/F | 済 | `ReevaluationPriority` と `WeightedReevaluationPriority`（上記「優先度の計算I/F」） |
| ゲーム別 confidence adapter（将棋） | 済 | `ShogiConfidenceAdapter` |
| ゲーム別 confidence adapter（Tetris・Mahjong の数値入力） | 済 | `ScoreMarginConfidenceAdapter`、`ProbabilityConfidenceAdapter` |
| 盤面・隠れ情報からの入力抽出 | 仕様不足（#217） | 各ゲームの特徴量と入力定義が未定義 |
| Priority Sampler との結線 | 仕様不足（#212） | 抽選に使う重みの調整方法が未定義（#208 の仕様待ち） |
| RelabelRecord との相互変換 | 仕様不足（#212） | 両型の利用箇所の整理が未了（#16 などの仕様待ち） |
| 評価結果の蓄積・重みの経験的調整 | 仕様不足（#212） | 結果の保存先の設計が未定義 |

Tetris の得点差の尺度（margin_scale = 1.0）は仮の値で、#212 に紐づけます。得点単位が決まった時点で設定し直します。
