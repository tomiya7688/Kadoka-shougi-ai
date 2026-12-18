# 真昼のほうき星の設計（v1）

- 目的: 結果分布（Distributional Value）と局面ごとのリスク方針で着手を選ぶ公式 AI「真昼のほうき星」の、学習・評価・選択を定めます。
- 状態: 一部実装（分布の学習器、表現の比較、校正、局面の分類、方針と選択、C++ の USI エンジン（1 手先）を実装。v2 の対局（MultiPV の定跡で各 100〜200 局）では、同じ計算量の比較で得点率 0.5125（差は示せず）、相手を変えた対局で根の探索は 0 勝 53 敗、深さ 2 の αβ は 6 勝でした。深さ 2 の αβ は採用しません（5.14）。学習による方針の選択は依存（判断記録 D-5）です。[欠落リスト](../development/gap_lists/hirumae-houkiboshi.md) 参照）。
- 最終確認日: 2026-12-18
- Issue: [#308](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/308)（親 #205、関連 #16 #302。#443 の Expert 契約を参照）
- 親ページ: [Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)

> **本ページは日本語正本（canonical document）です。** 汎用の分布・校正の部品は Preset として #302 の方針に従い、本 AI 専用の方針と manifest だけを公式 AI として分けます。

## 要約

真昼のほうき星は、候補手ごとに「結果の分布」を持ち、局面の文脈で危険度の見方を選んで着手します。
本 v1 で実装したものと、実測した結果は次のとおりです。

- 対局記録（usi_match の games.jsonl）を再生し、局面ごとの特徴量と手番側視点の結果（勝ち 1、引き分け 0、負け -1）を作る（`game_replay.py`）。
- 結果分布を、カテゴリ分布（9 支持点）と分位点（9 分位）の 2 つの線形学習器で学ぶ（`learner.py`。NN ではない）。
- 自己対局 120 局（2 組の対局設定）で学習し、表現の比較・校正・局面の分類・遅延を実測する（`train_value.py`）。
- 相手を変えた評価（学習に使わない対局相手）を行い、分布の外れを記録する。
- 賢者メリースライム向けの報告形式を、能力の宣言（視点・値域・取消の契約）つきにした。

強さ（実対局の勝率）、探索への接続、同一計算量の A/B、リーグ実行は未実施です。

## 1. 値の表現

値域は [-1, 1] とし、+1 が勝ち、0 が引き分け、-1 が負けです。

| 表現          | 実装                                          | 持つ情報                       | 制約                  |
| ----------- | ------------------------------------------- | -------------------------- | ------------------- |
| categorical | `CategoricalDistribution`（学習は `learner.py`） | 支持点と確率（W/D/L 相当を含む）        | 支持点は昇順で重複なし。確率の和は 1 |
| quantile    | `QuantileDistribution`（学習は `learner.py`）    | 等確率 1/n の代表値（水準 (i+0.5)/n） | 値は非減少（推論時に昇順へ並べる）   |

- 学習の目標値は、categorical では両隣の支持点へ線形に配分した確率（two-hot）にして交差エントロピーで学び、quantile では pinball 損失で学びます。
- 勝ちの閾値は 0.5、負けの閾値は -0.5 です（`WIN_THRESHOLD`、`LOSS_THRESHOLD`）。
- 「勝ちの確率」は、値が 0.5 を超える確率に、値 0 の確率の半分を足したものです（学習後の校正と測定で使う期待勝率）。

## 2. 危険度指標

`risk_metrics` が次の辞書を返します。方針は、この辞書の値を重みつきで足して点数にします。

| 指標                            | 意味                          |
| ----------------------------- | --------------------------- |
| expected_value                | 期待値                         |
| win_probability               | 値が 0.5 を超える確率               |
| comeback_probability          | 値が 0 を超える確率                 |
| downside_probability          | 値が 0 を下回る確率                 |
| tail_risk                     | 値が -0.5 を下回る確率              |
| variance                      | 分散（不確実性の一つ）                 |
| cvar                          | 下側 10% の平均（既定の alpha = 0.1） |
| lower_quantile・upper_quantile | 0.1 と 0.9 の分位点              |
| entropy                       | エントロピー（分位点表現は None）         |

同じ期待値でも、CVaR と分散が違えば別の候補として扱います（`tests/hirumae_houkiboshi/selector_test.py` と `distribution_test.py`）。

## 3. 局面の文脈と方針

`GameContext` は、現局面の期待値（advantage）、段階（phase）、残り時間（remaining_ms）、不確実性（uncertainty）、目的（objective）、終局かどうか（terminal）を持ちます。

方針の選び方（`select_policy_name`）は次の順です。

1. 目的が `ev_only` なら期待値方針（`ev`）。
2. 残り時間が `SHORT_TIME_MS` 未満なら期待値方針。分布の計算量を抑えるためです。
3. advantage が `ADVANTAGE_HIGH` 以上なら安全方針（`safe`）。
4. advantage が `ADVANTAGE_LOW` 以下なら上振れ方針（`upside`）。
5. それ以外は期待値方針。

| 方針     | 重み（初期値）                               | 狙い                       |
| ------ | ------------------------------------- | ------------------------ |
| ev     | 期待値 1                                 | 通常の scalar value 相当の比較基準 |
| safe   | 期待値 1、CVaR 0.5、分散 -0.1、tail_risk -0.2 | 優勢時に、下側の崩れを減らして勝ち切る      |
| upside | 期待値 1、comeback_probability 0.3、分散 0.1 | 劣勢時に、分散と戻りの確率を取りにいく      |

閾値と重みは #308 の本文に値が無いため、初期値です。下の「5. 校正と版」の実測で、局面の分類（優勢・互角・劣勢）の校正を確かめました。方針の重みそのものは、対局で比べていないため未確定です。

## 4. 着手選択

`select_move` は次の順で 1 手を選びます。

1. 終局局面、空の候補、重複する手名は `SelectionError` にする。
2. 証明済みの勝ちがあれば、その中で最初の手を選ぶ（方針は `forced`）。
3. 証明済みの負けでない候補が無いときだけ、負けの中で最初の手を選ぶ。
4. 残りを方針で採点し、最大の点数の手を選ぶ。同点は並びが先の手。
5. 取消要求（`cancel_check`）が真なら `SelectionCancelled` を送出する。

`rerank_root` は根の候補を点数順に並べ直します（勝ちが先頭、負けが末尾）。
`extra_search_moves` は分散が `EXTRA_SEARCH_VARIANCE`（0.25）以上の候補を、追加探索の候補として返します。
`flip_candidates` は手番が入れ替わった視点へ分布を反転します（符号反転と並べ直し）。

## 5. 学習・校正・比較の実測

### 5.1 データ

| 項目   | 内容                                                                                                                                     |
| ---- | -------------------------------------------------------------------------------------------------------------------------------------- |
| 生成   | `kadoka_usi_engine`（[USI エンジン](../specifications/KADOKA_USI_ENGINE.md)）の自己対局を `usi_match` で行う（1 手 10000 nodes）                         |
| 対局 A | 深さ 2・既定の評価（駒の価値と玉安全）対 深さ 3・機動力 2 の評価。60 局（`tools/hirumae_houkiboshi/data/selfplay_mobility_vs_material.jsonl`）                         |
| 対局 B | 深さ 3・駒の価値のみ対 深さ 2・玉安全と駒の配置。60 局（`tools/hirumae_houkiboshi/data/selfplay_pst_vs_material.jsonl`）。結果は A の 30 勝、B の 0 勝、30 分（最大手数による引き分け） |
| 設定   | `tools/hirumae_houkiboshi/match_configs/`（`<KADOKA_USI_ENGINE>` を絶対パスに置き換えて使う）                                                         |
| 局面数  | 120 局から 9,561 局面（train 6,947、valid 1,389、test 1,225。局単位で分割、seed 308）                                                                   |

対局 A は途中で止めた（120 局の予定を 60 局で打ち切った。`summary.json` は無い）。その時点の 60 局を使った。対局 B は予定どおり 60 局。

### 5.2 学習と選択

- 学習は Adam で 400 回更新する。学習率と重み減衰は、valid の交差エントロピーで選ぶ（候補は学習率 0.01〜0.2、重み減衰 1e-5〜1e-2）。
- 選ばれた値は学習率 0.1、重み減衰 1e-5 である。重み減衰は候補の下端で、より弱い正則化の方が valid で良かった。
- 学習の損失は 2.441 から 0.476 に下がった（カテゴリ交差エントロピーと分位点の pinball の和）。

### 5.3 表現の比較（test）

| 表現                     | 平均 pinball（水準 0.1・0.25・0.5・0.75・0.9） | 期待値の誤差（MAE） | パラメータ数 |
| ---------------------- | ------------------------------------ | ----------- | ------ |
| categorical            | 0.0930                               | 0.341       | 297    |
| quantile               | 0.1557                               | 0.483       | 297    |
| scalar（最小二乗、従来の 1 値相当） | —                                    | 0.457       | —      |

- 無作為分割（同じ対局相手の局面）では、categorical が pinball と MAE の両方で良い。
- 相手をずらした評価（5.5）では、categorical の pinball が 0.302、quantile が 0.240 で、quantile が良い。両方の平均はほぼ同じ（0.1975 と 0.1976）。
- 既定は categorical とする。理由は、同じ対局相手の局面で明確に良いためである。退けた案は quantile の既定化である。

### 5.4 校正（valid で選び、test で測る）

- 校正は期待勝率への Platt 変換（傾き・切片の総当たり、valid の対数損失で選択）。
- 無作為分割では、valid で選ばれたのは恒等（傾き 1、切片 0）で、校正前後が同じ値になった。test の Brier 0.087、対数損失 0.550、ECE 0.034。
- 分位点の被覆率は、水準 0.056 で 0.043、水準 0.944 で 0.962 だった（報告 JSON の `quantile_coverage`）。

### 5.5 対局相手をずらした評価（held-out opponent）

対局 A で学習し、対局 B の局面で評価した（学習に使わない相手）。

| 指標    | 校正前   | 校正後（valid で選んだ Platt） |
| ----- | ----- | --------------------- |
| 対数損失  | 0.915 | 0.736                 |
| ECE   | 0.188 | 0.113                 |
| Brier | 0.126 | 0.092                 |

- 相手が変わると、分布は過信になる（ECE 0.188）。校正で改善するが、なお不足する。
- カテゴリ分布の交差エントロピーは 7.08 と大きい。学習に無い結果に確率をほぼ 0 と置いたためである。

### 5.6 局面の分類（優勢・互角・劣勢）

校正後の期待勝率で局面を分け、予測と実測を比べた（`risk_buckets`）。

| 区分  | 件数（無作為分割） | 予測の勝率 | 実測の勝率 | 予測の下振れ確率 | 実測の負け割合 |
| --- | --------- | ----- | ----- | -------- | ------- |
| 優勢  | 299       | 0.873 | 0.868 | 0.113    | 0.127   |
| 互角  | 623       | 0.497 | 0.498 | 0.130    | 0.136   |
| 劣勢  | 303       | 0.121 | 0.129 | 0.869    | 0.871   |

相手をずらした評価では、優勢は予測 0.730 に対し実測 0.582、劣勢は予測 0.251 に対し実測 0.414 で、ずれが大きい（5.5 と同じ原因）。

### 5.7 遅延と大きさ

- 1 局面の推論（categorical と quantile の両方）は、CPU の numpy で約 0.03 ミリ秒。一括では 1 局面あたり約 0.0006 ミリ秒。
- 重みは 594 個の数値（約 4.7 キロバイト）。

### 5.8 同一計算量の A/B（scalar 基準との比較）

- 設定: `tools/usi_match` で先後を入れ替えて対局する。`go` は `per_move` の `nodes 10000` の固定とし、時間制は使わない（リーグ対局の時間切れの修正が未完了のため。判断記録 D-1）。開始は 8 手の定跡（MultiPV の候補から生成し、相違を確かめた上で 100 通り）、`max_plies` は 300、seed は 308。設定は `tools/hirumae_houkiboshi/match_configs/` と `reports/` の要約を参照。
- 比較: a は真昼のほうき星（規則的な方針の選択、根の探索）、b は同じモデルで期待値だけを使う `Policy ev`（scalar の値に相当）。
- 結果（200 局、`reports/match_v2_root_auto_vs_ev_summary.json`）: a の勝ち 52、b の勝ち 47、引き分け 101。a の得点率は 0.5125（Wilson 95% 区間 [0.444, 0.581]）。区間が 0.5 を含むため、方針の切り替えによる差は示せません。
- 訂正: 以前の 5.8（109 局、勝率 0.486）と 5.9 の一部は、エンジンに MultiPV が無く定跡が 1 通りに固定されていた実行の結果です。その数値は無効とし、本節の v2 の結果で置き換えます。

### 5.9 相手をずらした対局（held-out opponent）

- 相手: `kadoka_usi_engine` の深さ 1・`material=1`。学習に使った対局（深さ 3 の material、深さ 2 の pst）とは別の設定です。同じ開始（v2 の定跡 100 通り）、同じ nodes 10000、100 局。
- 結果（`reports/match_v2_*_material_d1_summary.json`）:
  - 真昼（根の探索・auto）: 勝ち 0、負け 53、引き分け 47。得点率 0.235（Wilson 95% [0.163, 0.327]）。
  - `Policy ev`（根の探索）: 勝ち 0、負け 42、引き分け 58。得点率 0.290（[0.210, 0.385]）。
  - 真昼（ab2・auto）: 勝ち 6、負け 36、引き分け 58。得点率 0.350（[0.264, 0.447]）。
    - 注意（無効）: この ab2 の負け 36 局は、すべて `timeout`（usi_match の応答の待ち時間の超過）による負けで、盤上の結果ではありません。nodes 対局の既定の `timeout_margin_ms` は 5000 で、負荷の高い時に ab2 の 1 手が 5 秒を超えました。`timeout_margin_ms` を 60000 にして再実行します（5.14 に結果を書きます）。
- 解釈: 以前の「0 勝 100 敗」は、定跡が固定されていた実行の結果です。v2 でも根の探索（1 手先）は 0 勝ですが、負けの多くは相手の応手による負けと見られます（相手の詰みを 1 手先では見られないため）。深さ 2 の αβ は 6 勝を得ました（5.14）。
- 注意: 深さ 1 の評価は取る手を優遇しない（5.12）ため、対局の強さの差の原因は、この評価の特性にも由来します。

### 5.10 多層パーセプトロン（NN）との比較

- 学習: `train_value_mlp.py`（隠れ層 64、ReLU、two-hot の交差エントロピー、Adam、valid で早期終了）。GPU が無いため CPU で学習しました。分けは 5.1 と同じ規則（seed 308、局単位）。
- 結果（test）: 交差エントロピーは NN 0.2208、線形 0.3016（線形は学習率 0.1・L2 1e-5 の固定値）。一方、Brier と ECE は線形の方が良いか同等です（Brier 0.0587 対 0.0602、ECE 0.0234 対 0.0268）。`reports/value_mlp_v1_report.json`。
- 判断（NN を採らない理由）: 同じ分け（seed 308、局単位）の test で比べると、Brier は線形 0.05873、NN 0.06015、ECE は線形 0.02337、NN 0.02682 です。校正（Brier と ECE）は本 AI の採用基準（calibrated distribution）なので、線形が上回ります。NN が良いのは交差エントロピー（0.2208 対 0.3016）と対数損失（0.6111 対 0.6121）ですが、後者の差は 0.001 で、校正の基準を上回りません。さらに NN は C++ への推論の移植が無く、対局の強さも測っていません。よって線形を採ります。
- 再検討の条件（事前に登録）: NN は、同じ分けで Brier と ECE の両方が線形以下、かつ対数損失が線形より 0.01 以上小さい時だけ、移植と対局の測定に進みます。

### 5.11 特徴量の追加（駒得と玉安全）

- 追加: 特徴量に「駒得」（手番側の駒の価値の合計から相手側を引いた値 ÷ 1000）と「玉安全の差」（手番側の玉の隣接 8 マスの味方の駒数から相手側を引いた値 ÷ 30）を加えました（`FEATURE_DIM` は 32 から 34）。定義は既存の評価（`tools/alpha_beta` の `MaterialEvaluator` と `KingSafetyTerm`）と同じです。C++ は同じ関数を呼び、Python の値との一致は fixture（`tests/hirumae_houkiboshi/fixtures/features_pst_game0.json`）で確かめます。
- 版: 特徴量の版（`FEATURE_SCHEMA`）をモデルの版の名前に含めました。新しいモデルは `distvalue-linear-v1-e2b60970e61f` です。旧モデル（`b6a6fcddf706`、32 次元）は履歴として残し、エンジンは使いません。
- 精度（test、同じ分け）: 旧 Brier 0.08700、新 0.08694。対数損失は旧 0.54978、新 0.55017。ECE は旧 0.03364、新 0.03442。ほぼ変わりません。
- 注意: 駒得は、盤上と持ち駒の駒数の線形結合で表せます（既存の 30 個の数の特徴量の線形結合）。そのため、線形モデルにとって新しい情報は玉安全の差だけです。駒得を加えた後も、取る手の期待値は他の手より低いままでした（5.12）。

### 5.12 順位の切り分け（駒得だけの評価との比較）

- 方法: `tools/hirumae_houkiboshi/ranking_check.py`（局面の順位）と `move_ranking_check.py`（根の手の順位、エンジン報告との照合）で測ります。
- 局面の順位（test の 1225 局面、勝敗のある 766 局面の組の一致率。`reports/ranking_check_v2.json`）: 分布 Value の期待値 0.881、駒得だけ 0.617、玉安全だけ 0.490。モデルは勝敗の並びを駒得より良く当てます。
- 根の手の順位（対局記録の局面 150 件。`reports/move_ranking_v2_root.json`）:
  - 照合: エンジンの報告の期待値と Python の期待値（同じ局面、同じモデル、根の視点）の最大差は 4.8e-11 で、特徴量と反転は一致しています。
  - 取る手（根の駒得が増える手）がある局面は 100 件。その局面で、取る手の期待値は他の手より平均で 0.126 低い。エンジンが取る手を選んだ割合は 33%。
  - 取る手の期待値の順位（0 が最上位、1 が最下位）の平均は 0.507。取る手が期待値の上で優遇されていません。
- 解釈: 5.9 で 0 勝だった原因は、特徴量の欠落ではなく、線形モデルが深さ 1 の手の差として駒得を優遇しないことと見られます。局面の順位は良いため、深さ 1 の比較（子局面の差）で駒得を重く見ていないことになります。原因を完全に特定するには、学習データの対局が取る手の結果をどう含むかを調べる必要があり、未了です。
- 退けた案: 「駒数の特徴量が無いから負ける」という仮説は、駒数の線形結合で既に表せるため、退けます（5.11 の注意）。

- 切り分け（0 勝の原因の数字。`tools/hirumae_houkiboshi/mate_exposure.py`）: a の手のあとに、相手の 1 手詰めが残っていた回数を数えました。
  - 根（auto）対 material d1: 負けた 53 局は、すべて最後の a の手のあとに相手の 1 手詰めがありました（53/53）。a の全手 8127 のうち 53 手（0.0065）。
  - ev 対 material d1: 負けた 42 局は、すべて（42/42）。a の全手 9227 のうち 42 手（0.0046）。
  - 根（auto）対 ev: 負けた 47 局は、すべて（47/47）。a の全手 20305 のうち 47 手（0.0023）。
  - よって 0 勝の原因は、根の 1 手先の探索が相手の 1 手詰めを見られないことです。特徴量や評価の不足ではありません。深さ 2 の αβ が詰みを見られるかは 5.14 で測ります。
- 取る手の切り分け（未了）: 取る手が 1 手先の期待値で不利になる原因は、上の数字（平均 −0.126）までしか分けていません。相手の応手（再取り）を含めた切り分けは、深さ 2 の結果（5.14）の後に行う未了の作業です。

### 5.13 held-out（相手をずらした対局）の再測定

- 特徴量を追加した版（34 次元、`distvalue-linear-v1-e2b60970e61f`）で、5.9 の設定を再測定しました。結果は 5.9 の表です（`reports/match_v2_root_auto_vs_material_d1_summary.json` ほか）。
- 特徴量の追加によって、0 勝は解消しませんでした。根の探索の方針（auto と ev）はどちらも勝てず、ab2 の auto だけが勝ちを得ました。

### 5.14 αβ（深さ 2・危険度の伝播）の A/B

- 設定: `Search ab2` の auto（a）と、同じ探索で `Policy ev`（b）。nodes 10000 の固定、先後を入れ替えた 100 局（D-2 の 200 局は時間の都合で未実施。判断の規則は 100 局でも満たせないことを確かめた上で、採否を決めました）。
- 結果（`reports/match_v2_ab2_auto_vs_ev_summary.json`）: a の勝ち 11、b の勝ち 8、引き分け 81。得点率 0.515（Wilson 95% [0.418, 0.611]）。
- 注意（無効）: この 100 局の結果は、15 局が `timeout`（応答の待ち時間の超過）による負けです。盤上の結果ではないため、下の 200 局の再実行で置き換えます。
- 判断（D-2）: 採用の条件（得点率 0.52 以上、かつ区間の下限が 0.5 超）を満たさないため、ab2 の auto は採りません。既定は `Search root` のままとします。
- 相手をずらした対局（5.9）では、ab2 の auto が根の探索より勝ちを得ました（6 勝、対 0 勝）。これは 5.9 の相手での結果で、同じ計算量の直接の比較ではないため、採用の根拠にはしません。
- 遅延: ab2 は根の探索の約 3.7 倍（中央値 135.5 ms 対 36.5 ms、負荷下）。

- 有効な再実行（200 局、`timeout_margin_ms` 60000、`reports/match_v2_ab2_auto_vs_ev_200_summary.json`）: a の勝ち 8、b の勝ち 5、引き分け 187。得点率 0.5075（Wilson 95% [0.439, 0.576]）。timeout は 0 件、終局は max_plies 187 と resign 13 です。D-2 の条件（0.52 以上、下限 0.5 超）を満たさず、ab2 は採りません。
- 深さ 3（`Search ab3`）: 実装済み（`search_depth3`、`risk_search.cpp`、テスト `test_depth3_matches_full_minimax`）。遅延は 1 手あたり約 876 ms（負荷下の中央値。ab2 は 84 ms）。ab3 対 ab2 の 200 局は未完了（作業場の `out500_ab3_auto_vs_ab2` で実行中）。判定は D-2 と同じ規則で、深さの選択は、ab3 が規則を満たした時だけ ab3 とします。
- 材料 d1 に対する ab2 の再実行（timeout_margin_ms 60000）は未完了（`out500_ab2_auto_vs_material_d1`）。5.9 の 6 勝は無効です。


## 判断記録

- D-1（対局の計算量）: リーグ対局の時間切れの修正（共通部分）が未完了のため、時間制を使わず `nodes 10000` の固定で比べます。同じ条件での比較に限り、強さの判定に使います。
- D-2（探索への接続）: 既定の `Search root` は、根の合法手ごとに 1 手先の子局面の分布を求め、根の視点へ反転して方針で選びます（`tools/hirumae_houkiboshi/src/usi_main.cpp`）。`Search ab2` は、相手の応手を含む 2 手先の αβ です（`src/risk_search.cpp`）。葉の点数は根の方針（auto は文脈で決めた方針）で付け、相手は点数が最も低い応手を選びます（risk-sensitive backup）。採否の判定を先に決めます。比較は `ab2` の auto（危険度の伝播）対 `ab2` の ev（scalar の伝播）で、同じ nodes 10000 の固定、先後を入れ替えた 200 局です。採用の条件は、勝率が 0.52 以上で、Wilson 95% 区間の下限が 0.5 を超えることです。満たさなければ、既定は `root` のままとし、`ab2` の auto は採りません。
- D-3（証明の扱い）: 相手に合法手が無い子局面（詰み）は、証明済みの勝ちとして最優先にします。負けの証明は、1 手先では行いません。
- D-4（候補の出力）: エンジンは `info string hirumae_report` の 1 行に、候補ごとの手・証明結果・危険度指標・支持点の確率を JSON で出します。賢者メリースライムの接続は、この形式を入力にします。
- D-5（学習による方針の選択）: 実装した部分は、学習データの選び方（`tools/hirumae_houkiboshi/policy_dataset.py` の `select_games`）と判定（`is_adopted`）です。選び方は三つで、`league`（リーグの全対局）、`self`（真昼のほうき星の手を含む局だけ）、`random_split`（局単位で seed 308 の乱数に従い学習と検証に分ける）です。判定の条件は学習の前に `JUDGEMENT` に固定しました。同じ探索（`ab2`）と同じ nodes で、学習による方針の選択が規則的な選択（auto）に対して、200 局以上、得点率 0.52 以上、Wilson 95% 区間の下限が 0.5 超のときだけ採ります（D-2 と同じ規則）。未了は、方針ごとの結果のラベル（各局面で ev・safe・upside を指した時の対局結果）を作る対局の実行です。この実行は計算量が大きいため、本ブランチの次の作業で行います。

## 6. 公式 Preset と汎用 Preset の分離

- 汎用の部品（`distribution.py`、`calibration.py`、`benchmark.py` の一部、`game_replay.py`、`learner.py`）は、他の AI からも使えます。
- 本 AI 専用の方針（`risk_policy.py` の `POLICIES`）と manifest の `official_presets` は、真昼のほうき星だけが使います。
- `validate_manifest` は、公式 Preset と汎用 Preset の名前が重なるとエラーにします。

## 7. 賢者メリースライムとの接続（I/F のみ）

### 7.1 候補ごとの報告（エンジンの出力）

エンジンは、`go` に対して `info string hirumae_report <JSON>` を 1 行出し、そのあとに `bestmove` を出します（D-4）。
JSON は 1 行で、次の項目を持ちます（`src/usi_main.cpp` の `candidate_report`、形式の検査は `tools/hirumae_houkiboshi/report_schema.py`）。

| 項目 | 型と範囲 | 意味 |
| --- | --- | --- |
| `format` | 文字列（`risk-expert-report-v1` 固定） | 報告の形式の版。項目を変えたら上げる |
| `model_version` | 空でない文字列 | 予測モデルの版（チェックポイントの `model_version`） |
| `search` | `root` または `ab2` | 探索の方式（`root` は根の 1 手先、`ab2` は相手の応手を含む 2 手先の αβ） |
| `policy` | `ev`・`safe`・`upside`・`forced` | 選んだ方針。`forced` は証明済みの勝ち・負けで決まった時 |
| `chosen` | USI の手 | 選んだ手（`bestmove` と同じ） |
| `advantage` | [-1, 1] | 根の期待値（局面の優勢の度合い） |
| `candidates` | 1 件以上の列 | 候補ごとの下の項目 |

候補（`candidates` の 1 件）は次の項目を持ちます。値はすべて根の手番側の視点です。

| 項目 | 型と範囲 | 意味 |
| --- | --- | --- |
| `move` | USI の手 | 候補の手 |
| `proven` | `win`・`loss`・`none` | 証明済みの勝ち・負け（相手または根に合法手が無い局面） |
| `expected_value` | [-1, 1] | 期待値 |
| `win_probability`・`comeback_probability`・`downside_probability`・`tail_risk` | [0, 1] | 勝ち、戻り、下振れ、-0.5 未満の確率 |
| `variance` | [0, 4] | 分散 |
| `cvar` | [-1, 1] | 下側 10% の平均 |
| `probs` | 9 個の非負の数、合計 1 | 支持点 linspace(-1, 1, 9) の確率 |

### 7.2 能力の宣言（賢者メリースライムの Expert 契約）

`expert_interface.py` の `build_expert_report` は、同じ内容を Python で作り、`capability`（視点 `side_to_move`、値域 [-1, 1]、出力の種類、取消の契約、不確実性の表現）を添えます。
取消の契約は、呼び出し側が選択の前に取消を確認し、取消時は止めることです（エンジンでは `go` の 1 回の計算が短いため、探索の途中の取消は行いません）。

- 正本の選択: #16（Meta-AI の一覧）と #443（Expert の契約）のどちらを正とするかは未確定です。より新しく、能力・コスト・取消を定める #443 を採ります。退けた案は #16 の一覧のみに合わせる方式です。
- 検査: `tests/hirumae_houkiboshi/report_schema_test.py` が、正しい例と誤った例（形式、範囲、確率の合計、選んだ手の一致）を検査します。`usi_engine_test.py` は、エンジンの実際の出力をこの検査に通します。

### 7.3 未了（依存）

- 依存: 賢者メリースライム Engine（#16）。メリースライム本体が報告を読んで手を選ぶ呼び出しは、Engine が無いため未実施です。本 AI の出力は、この節の形式で固定しています。
- 実際の接続（メリースライム側の呼び出し）は未実装です。

## 8. 比較と評価の枠組み

- 表現の比較: `benchmark.py` の `benchmark_representations` は合成データ用です。実データでの比較は `train_value.py` の `representations` が行います（5.3）。
- 勝率の区間: `wilson_interval` は、引き分けを 0.5 勝として数えた勝率の 95% 区間を返します。同一計算量の A/B の判定に使う部品です。
- 比較の順番（scalar 基準、期待値選択、固定の方針、学習した方針、探索統合）のうち、オフラインで行ったのは scalar との期待値誤差の比較（5.3）と、局面の分類の校正（5.6）だけです。
- Pareto 評価: `pareto.py` の `pareto_front` が、候補の指標（遅延・メモリ・校正誤差などは小さいほど良く、強さは大きいほど良い）から非劣の候補名を返します。強さの列は実対局の結果が要るため、現時点では入力に含めていません（#308。依存: リーグ対局の時間切れの修正（#308））。

## 9. 版と manifest

- 予測の版（`model_version`）は学習データの SHA-256 から作ります（`distvalue-linear-v1-<先頭 12 文字>`）。
- 校正の版（`calibration_version`）は、校正の方法と学習データの SHA-256 から作ります（`calibration-v1-platt-<先頭 12 文字>`）。予測の版とは別に上げます。
- チェックポイントは `tools/hirumae_houkiboshi/checkpoints/` にあります（現在は `distvalue-linear-v1-b6a6fcddf706.json`）。
- manifest（`tools/hirumae_houkiboshi/manifest.json`）は、版の一覧と、リーグに入れる設定（`league`）、学習プロファイル（`learning_profile.json`、`learning_profile.py` で検査済み）を持ちます。
- 学習は `python3 tools/hirumae_houkiboshi/train_value.py <games.jsonl> [--holdout <games.jsonl>]` で再現できます。

## 10. 矛盾と未確定の選択（理由と退けた案）

- 学習器の種類: #308 は NN を想定するが、本作業では GPU・学習基盤が無いため線形学習器にした。退けた案は NN（GPU が無く、学習の再現が難しい）。
- 学習データ: #308 の教師（AI Pool 対局、深い探索）は未整備のため、本 AI 自身の自己対局（2 組）にした。退けた案は他の公式 AI の対局（未整備）。
- 閾値（優勢・劣勢の 0.6 / 0.4、勝ち 0.5、負け -0.5、残り時間 1 秒、分散 0.25）: Issue 本文に値が無いため、既存の初期値を維持した。
- 校正の探索範囲: 傾き 0.25〜5、切片 -1〜1 の総当たりで、valid の対数損失が最小の組を選んだ。
- 学習率と重み減衰: valid の交差エントロピーで選んだ。重み減衰は候補の下端で、さらに弱くしても改善する可能性がある。
- 表現: 5.3 のとおり categorical を既定にした。
- 対局の制限: 10000 nodes の固定とした。同じ条件で再現でき、時間制より速いため。
- Expert の正本: 7 のとおり #443 を採った。

## 11. 未実装（未達）

- リーグ対局（League 実行）による強さの測定。依存: リーグ対局の時間切れの修正（共通部分。Issue 番号は未確認。GitHub の検索で該当の Issue が見つからないため、番号を確かめて記入する。状態: 未完了）。同じ計算量の A/B（5.8）と相手を変えた対局（5.9）は、固定の nodes で実施済みです（v2 の定跡で再実施）。
- αβ の値の伝播（risk-sensitive backup）は深さ 2 まで C++ に実装し、5.14 の A/B で採否を決めました（不採用。既定は根の 1 手先の探索）。深さ 3 以上への拡張は未実施です。
- 学習による方針の選択（adaptive risk）。方針ごとの対局結果が要るため未実施です。規則的な選択（`select_policy_name`）だけを C++ と Python で実装しています。
- AI Pool・League への実登録（設定は manifest にある。実行は全 AI 完了後に主担当が行う）。
- メリースライムへの実接続。エンジンの `info string hirumae_report` の JSON が入力の形式です（D-4）。
- NN の採用。5.10 のとおり CPU で学習したが、校正と Brier で線形を上回らず、採用しません。

## 12. Issue #308 の完了条件と実装場所

| 完了条件 | 実装場所（ファイル） | 状態 |
| --- | --- | --- |
| 公式AI manifest | `tools/hirumae_houkiboshi/manifest.json`、`learning_profile.json` | 達成 |
| Distributional Value model | `tools/hirumae_houkiboshi/learner.py`、`train_value.py`、`train_value_mlp.py`、C++ の `src/distribution_value.cpp` | 部分（線形は C++ で推論。NN は CPU で学習したが採用しない。5.10） |
| 複数distribution representationのbenchmark | `train_value.py`（representations）、`benchmark.py` | 達成 |
| calibrated win/return distribution | `calibration.py`、`train_value.py`（Platt） | 達成 |
| adaptive risk decision | `risk_policy.py`（`select_policy_name`）、`src/risk_selector.cpp` | 部分（規則的な選択のみ。学習による選択は未達） |
| 優勢/互角/劣勢でのrisk policy検証 | `risk_policy.py`、`train_value.py`（局面の分類）、5.8（ev と auto の比較） | 部分（分類は検証。方針の差は 5.8 の 200 局では示せない） |
| search integration | `src/usi_main.cpp`（根の 1 手先、`Search ab2`）、`src/risk_search.cpp`（深さ 2 の αβ） | 達成（深さ 2 まで。5.14 で ab2 は不採用、既定は root） |
| same-compute scalar baseline A/B | `tools/usi_match`、`tools/hirumae_houkiboshi/reports/match_v2_root_auto_vs_ev_summary.json`（5.8） | 達成（200 局、得点率 0.5125、区間 [0.444, 0.581]。差は示せず） |
| held-out opponent benchmark | `tools/hirumae_houkiboshi/reports/match_v2_*_material_d1_summary.json`（5.9） | 部分（100 局。真昼の根は 0 勝 53 敗。ab2 は 6 勝。5.13 で再測定） |
| latency/memory/strength Pareto評価 | `pareto.py`（`pareto_front`）、5.14（遅延・メモリ・強さ） | 部分（遅延: 根 36.5 ms、ab2 135.5 ms。メモリ約 13 MB。強さ（material d1 に対する得点率）: 根 0.235、ev 0.290、ab2 0.350。同じ条件の比較は 5.9 のみ） |
| AI Pool / League登録 | `manifest.json` の `league` | 部分（設定のみ。実行は依存: リーグ対局の時間切れの修正（#308）） |
| checkpoint/versioning | `learner.py`（`save_checkpoint`）、`manifest.py` | 達成 |
| 賢者メリースライムRisk-aware Expert I/F | `expert_interface.py`（`build_expert_report`）、`src/usi_main.cpp`（`hirumae_report`）、`report_schema.py` | 部分（報告の形式はテストで固定。依存: 賢者メリースライム Engine（#16）） |
| 汎用Distributional/Risk Presetとの分離 | `manifest.py`（`validate_manifest`） | 達成 |

- 単体テストは `tests/hirumae_houkiboshi/` にあり、CMake の `hirumae_houkiboshi_python_test` で実行します（`ctest -R hirumae`）。

## 関連

- [欠落リスト](../development/gap_lists/hirumae-houkiboshi.md)
- [危険度を重視する探索戦略（v1）](../training/RISK_SEARCH_STRATEGY_V1.md)
- [Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)
- [USI エンジン](../specifications/KADOKA_USI_ENGINE.md)
