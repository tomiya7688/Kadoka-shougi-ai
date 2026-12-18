# 真昼のほうき星の設計（v1）

- 目的: 結果分布（Distributional Value）と局面ごとのリスク方針で着手を選ぶ公式 AI「真昼のほうき星」の、推論と選択の部分を定めます。
- 状態: 実装済み（純粋ロジックとテスト）。学習・AI Pool 対局・League 登録・実測は未実施です（[欠落リスト](../development/gap_lists/hirumae-houkiboshi.md) 参照）。
- 最終確認日: 2026-12-18
- Issue: [#308](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/308)（親 #205、関連 #16 #302）
- 親ページ: [Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)

> **本ページは日本語正本（canonical document）です。** 汎用の分布・校正の部品は Preset として #302 の方針に従い、本 AI 専用の方針と manifest だけを公式 AI として分けます。

## 要約

真昼のほうき星は、候補手ごとに「結果の分布」を持ち、局面の文脈で危険度の見方を選んで着手します。
本 v1 では、次を実装します。

- 結果分布を、支持点と確率（categorical）と、等確率の分位点（quantile）の 2 つで表す。
- どちらにも同じ指標（期待値、分散、勝ち・負けの確率、CVaR、分位点、エントロピー）を求める共通 I/F を用意する。
- 予測勝率と分位点の校正（Brier、対数損失、ECE、分位点の被覆率、pinball 損失）を測る。
- 優勢・互角・劣勢と残り時間から、安全・期待値・上振れの 3 方針のどれを使うかを決める。
- 証明済みの勝ちを最優先し、証明済みの負けは避け、同点は並び順で決める。
- 賢者メリースライム向けに、各手の危険度と版を含む報告を返す。
- 予測の版と校正の版を別に管理する manifest を置く。

学習済みの重み、実対局による比較、学習データの作成は本 v1 の範囲外です。

## 1. 値の表現

値域は [-1, 1] とし、+1 が勝ち、0 が引き分け、-1 が負けです。

| 表現          | 実装                        | 持つ情報                       | 制約                  |
| ----------- | ------------------------- | -------------------------- | ------------------- |
| categorical | `CategoricalDistribution` | 支持点と確率（W/D/L 相当を含む）        | 支持点は昇順で重複なし。確率の和は 1 |
| quantile    | `QuantileDistribution`    | 等確率 1/n の代表値（水準 (i+0.5)/n） | 値は非減少               |

quantile の平均・分散は代表値からの近似です。エントロピーは定義しないため None を返します。
勝ちの閾値は 0.5、負けの閾値は -0.5 です（`WIN_THRESHOLD`、`LOSS_THRESHOLD`）。
「勝ちの確率」は値が 0.5 を超える確率、「負け局面からの戻り確率」は値が 0 を超える確率です。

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

閾値と重みは、#308 の本文に値が無いため、現時点の初期値です。実測後に定めます。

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

## 5. 校正と版

- 指標: Brier、対数損失（確率を 1e-15 から 1 - 1e-15 に丸める）、ECE（既定 10 bin）、分位点の被覆率と水準との差、pinball 損失。
- 校正の版は `calibration-v1`（`CALIBRATION_VERSION`）です。モデルの版とは別に上げます。
- manifest（`tools/hirumae_houkiboshi/manifest.json`）は `model_version` と `calibration_version` を別のフィールドに持ち、`validate_checkpoint_record` は両者が空でなく、同じ値でないことを確かめます。
- 現在の manifest は `not-trained-v0` と `not-calibrated-v0` です。学習済みの版は未作成です。

## 6. 公式 Preset と汎用 Preset の分離

- 汎用の部品（`distribution.py`、`calibration.py`、`benchmark.py` の一部）は、他の AI からも使えます。
- 本 AI 専用の方針（`risk_policy.py` の `POLICIES`）と manifest の `official_presets` は、真昼のほうき星だけが使います。
- `validate_manifest` は、公式 Preset と汎用 Preset の名前が重なるとエラーにします。

## 7. 賢者メリースライムとの接続

`build_expert_report` は、候補ごとに危険度指標、証明結果、勝ち・負けの印、方針の名前、版（model と calibration）を含む JSON 形式の辞書を返します。
最善手だけでなく「どの手がどう危険か」を渡すための形式です。実際の接続（メリースライム側の呼び出し）は未実装です（#16、#443 の正本が未確定のため）。

## 8. 比較と評価の枠組み

- 表現の比較: `benchmark_representations` は、同じ学習データから categorical と quantile を作り、評価データの pinball 損失と期待値の誤差を比べます。データは `make_synthetic_outcomes`（seed 固定の合成データ）だけを使います。
- 勝率の区間: `wilson_interval` は、引き分けを 0.5 勝として数えた勝率の 95% 区間を返します。同一 compute の A/B の判定に使う部品です。
- 比較の順番（scalar baseline、期待値選択、固定の方針、学習した方針、探索統合）と、実対局での判定は未実施です。

## 9. 未実装（本 v1 の範囲外）

- Distributional Value の NN 学習、教師データ（AI Pool 対局、relabel）の作成。
- 同一 compute の scalar baseline との実対局 A/B、held-out opponent の実測。
- latency・memory・強さの Pareto 評価の実測。
- AI Pool・League への登録（[AI 構築キュー](../development/AI_BUILD_QUEUE.md) の手順に従う）。
- risk-sensitive backup の全ノード適用（独立 A/B の後に採否を決める）。
- メリースライムへの実接続。

## 関連

- [欠落リスト](../development/gap_lists/hirumae-houkiboshi.md)
- [危険度を重視する探索戦略（v1）](../training/RISK_SEARCH_STRATEGY_V1.md)
- [Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)

## 学習の共通規則

この AI の学習は、[学習の共通規則 v1](LEARNING_LOOP_RULE_V1.md)（D-54）に従います。自己対局による強化、明示的な高速化の実装、初期データの扱いを、この AI の完了条件として満たします。
