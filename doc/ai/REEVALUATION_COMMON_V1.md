# 再評価の共通部品 v1（ゲーム横断）

- 目的: 不確実性・Active Learning・Multi-engine Relabelingを、ゲームに依存しない共通部品として定めます。
- 状態: v1 仕様（共通の型・優先度・将棋adapter・勝敗以外の得点と確率分布の汎用adapter・リーグ結果からの重み調整の仕組みと、リーグ対局TSVからの観測の組み立ては実装済み。盤面からの入力抽出、結果の蓄積、実測による既定値の見直しは未実装）
- 親Issue: #205 / Issue: #212
- 最終確認日: 2026-12-25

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

重みは `tune_priority_weights`（`kadoka/reevaluation/weight_tuning.hpp`、ライブラリ `kadoka_reevaluation`）で、リーグ対局の結果から調整します。既定の重みは 0.5・0.5 のままで、調整するかどうかは観測数で決まります。

入力は `LeagueReevaluationObservation` です。リーグ対局の結果は `build_league_observations_from_tsv`（`kadoka/reevaluation/league_observation.hpp`、#212）で、対局ごとの TSV から組み立てます。

TSV の 1 行目は次の列名と完全一致させます（列順も固定）。2 行目以降は 1 対局 1 行です。

`game`・`dataset_id`・`dataset_revision`・`sample_id`・`confidence`・`uncertainty`・`engine_disagreement`・`evidence_count`・`outcome`

- `engine_disagreement` の空欄は「不一致が未提供」を表します。
- `outcome` は `win` か `loss` のみです。`loss` は元ラベルに基づく判断が負けた対局を表します。
- 同じ SampleKey と同じ根拠の値を持つ行を 1 つの観測にまとめ、対局数と負け数を数えます。根拠が 1 つでも違えば別の観測になります。
- 1 行目だけの入力は空の観測一覧になります。空の文字列は拒否します。

負け数が対局数を超える観測は、1 対局 1 行の形式では作られません。その検査は `tune_priority_weights` の契約検査が担います。

- `evidence`: 再評価の依頼時点の信頼度根拠
- `league_games` / `league_losses`: その元ラベルが使われたリーグ対局数と、そのうち元ラベルに基づく判断が負けた対局数（1以上・負け数は対局数以下）

観測された誤り率 `league_losses / league_games` を、元ラベルの誤りの代理指標として使います。

### 調整の手順

1. 観測数が `min_observations` 未満なら、調整せず 0.5・0.5 を返します（`adjusted` は false）。
2. 既定の重みで、対局数で重み付けした二乗誤差 `Σ games × (priority − 誤り率)² / Σ games` を求めます。
3. 信頼度の補数の重み `w` を、`min_weight` から `1 − min_weight` までの格子（`grid_steps` 分割）上で評価し、誤差が厳密に小さいものを採ります。既定の 0.5 を先に評価するため、同点では既定の重みを保ちます。
4. 不一致の重みは `1 − w` とします。不一致が未提供の観測は 0 として扱います（優先度の計算と同じ扱いです）。

### 既定値（すべて #212 の v1 仮の設定）

| 設定 | 既定値 | 理由 |
| --- | --- | --- |
| `min_observations` | 30 | 観測が少ないと、格子上の最小誤差が標本の揺れに埋もれるため、その下限として置きました。リーグ結果の実測で見直します。 |
| `grid_steps` | 20 | 0.05 刻みで探索します。既定の 0.5 を格子に含めるため偶数にしました。 |
| `min_weight` | 0.1 | どちらの信号も 0 にしないための下限です。0 にすると一方の根拠が常に無視されます。 |

退けた案:
- 観測ごとに重みを逐次更新する案（勾配法や指数移動平均）: 更新の順序で結果が変わり、試験で再現しにくいため退けました。
- 重みを連続値で最適化する案: 観測が少ない段階では過学習しやすいため、格子探索に留めました。

### 試験

`kadoka_reevaluation_weight_tuning_test` は、入力の拒否、観測不足での既定維持、信頼度の補数が誤り率を説明する時の上限への移動、不一致が説明する時の下限への移動、同点での既定維持、調整結果の優先度計算器への接続を確かめます。

## 未実装（依存）

- 盤面・隠れ情報から、Tetris の得点入力と Mahjong の確率分布を作る部分（依存: #217 の盤面特徴量と各ゲームの入力定義）
- Priority Sampler と本書の優先度I/Fの統合（依存: 重みの調整方法）
- RelabelRecord と ReevaluationResult の相互変換（依存: 両型の利用箇所の整理）
- 評価結果の蓄積（依存: 結果の保存先の設計）
- リーグ結果の実測による既定値（`min_observations`・`grid_steps`・`min_weight`）の見直し（依存: リーグ対局データ。学習の実測は本作業の範囲外）

## 仕様不足（#212）

完了条件（共通の依頼・結果の型、優先度のI/F、ゲーム別の信頼度adapterの定義）は実装と試験で満たしました。次の部分は、依存先の仕様が無いため本書では確定しません。

- Tetris の得点差入力（#217）: 盤面から得点差を作るには、得点の単位と `margin_scale` の既定値（現在は仮の 1.0）が必要です。得点単位が決まるまで、ゲーム別の値は未確定です。
- Mahjong の確率分布入力（#217 と麻雀の隠れ情報の定義）: 隠れ情報から分布を作る方法と、分布の要素（候補の集合）の定義が必要です。
- Priority Sampler との統合: 抽選の帯と本書の単一スコアのどちらを正とするかの仕様が必要です。
- RelabelRecord との相互変換: 将棋固有の型をどの範囲まで共通型へ写すかの仕様が必要です。
- 評価結果の蓄積: 保存先と形式の仕様が必要です。

## 作業の起点

- 選んだ枝: `claude/ai-issue-212-cont-1798025683`（#212 の遠隔枝のうち最も新しく、main より先行する枝。先行 2 コミットは共通型・優先度・adapter・試験・本書）。
- 理由: 同じ Issue の他の枝（nw29、w211n）より後に作られ、共通部品の実装と試験を最も多く含むため。
- 作業: この枝を worktree `cont/i212` に出し、origin/main を merge しました（すでに最新で差分なし）。
- 後続の作業: 最新の枝 `claude/ai-issue-212-obs-1798200000`（ba8221d）を取り込み、完了条件を再確認しました。仕様不足の節を追加しました。

## 検証

`kadoka_reevaluation_test` は次を確認します。

- 依頼の検証（空の識別子、評価器の0件・重複・空文字、範囲外・非整合の根拠、priorityの範囲）が拒否されること
- 重み付き優先度の既定値・指定重み・不一致の未提供時の値、無効な重みの拒否
- 将棋adapterが、正規化値（RD 350 → 0.5、depth 8 → 0.5、disagreement 0.25 → 0.75）を平均し、補数と根拠数3を返すこと、出典ratingだけの入力を拒否すること
- 得点差adapterが、差0で0、差と尺度が等しいときに0.5、絶対値の差を使い、不正な尺度・得点・不一致を拒否すること
- 確率分布adapterが、一点集中で1、一様分布で0、0の確率を正しく扱い、要素不足・範囲外・和が1でない分布を拒否すること
