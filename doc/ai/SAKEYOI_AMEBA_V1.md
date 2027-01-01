# 酒酔いアメーバ v1（Issue #325）

## 要約

- 目的: 自軍が利用できる駒の個体数（盤上の自駒と自分の持ち駒の合計）を主目的にする公式AI「酒酔いアメーバ」です。
- 状態: 実装中（達成 9 / 部分 4 / 未達 0。完了条件の実数は「完了条件の状態」の節）。学習の予測モデルは事前登録の第2回に合格しました。学習型の評価は、対局の監査を通していないため既定に使わず、「学習の完了」とは書きません。League の対局予定・Rating への登録は未確定です（依存 #323、#205）。
- 最終確認日: 2026-12-18
- 親ページ: [設計書の目次](../README.md)
- 関連: #205（親）、#317（Pure/Reference 候補）、#323（League GUI）、#325（本件）、#428（共通学習基盤）

## 背景と範囲

- 解決する問題: 通常の駒得 AI は駒価値の総量を最大化します。酒酔いアメーバは、駒の数そのものを主要な目的として評価し、捕獲と個体数の維持を読みます。
- 対象: 個体数の集計、個体数評価関数、1手の捕獲・取り返しの分析、Population 探索（PVS と αβ）、時間方針と適応リスク、学習型評価（Population Forecast）、telemetry、失敗分類、League 指標の計算、学習データの出力、A/B 対局の実行。
- 対象外: League への実登録と #323 の GUI（依存 #323、登録方式は未確定）。履歴依存の千日手（依存 #217）。

## 個体数の定義

- 個体数は、盤上の自駒（玉を除く）と自分の持ち駒（全種類の合計）の和です。
- 盤上と持ち駒は別々に記録します。打ちは持ち駒から盤上への移動なので、個体数は変わりません。二重計上は禁止です（テスト: `test_board_and_hand_are_not_double_counted`）。
- 玉は捕獲されない駒なので個体数に数えません。この扱いは #325 の仮の値です。

## 評価関数

```
Score = per_piece * (own_population - enemy_population)
        + (piece_value_correction_percent / 100) * material_margin    （補正が有効な場合のみ）
```

- `PopulationEvaluator` は手番側の視点の評価値を返します。`per_piece` の既定値は 100、補正の割合の既定値は 0 です（純粋な個体数）。
- 評価値は ±`kPopulationScoreLimit`（100000、#325 仮の値）で挟みます。詰みの基準点（1000000）より十分小さいので、個体数の評価が詰みや勝敗より上に出ません。
- 学習型の評価（`LearnedPopulationEvaluator`）は、現在の個体数の差に 100 を掛けた正確な値に、学習の項（増減の予測と、増加・崩壊の確率）を足します。学習の項は ±50 点に挟みます（係数と上限は #325 の仮の値）。第1版の「予測の個体数をそのまま使う」形は、駒の少ない局面で予測が外れて符号が逆になったため、この形に変えました（後の「学習の結果」を参照）。

## 探索

- `pvs_search`: 主変化探索。根の最初の手は全窓、以降はゼロ窓で探索し、窓の中なら全窓で再探索します。反復深化で、上限に達した深さの結果は捨てます（#325 段5の PVS）。
- `PopulationSearch::search`: αβ探索（既存の `AlphaBetaSearch`）に個体数評価を渡します。
- `PopulationSearch::select_pure_count_greedy`: 1手読みで、着手後の個体数の差が最大の手を選びます。同点は生成順で先に出た手です（比較の基準であり、公式AIの本体には使いません）。
- 詰みと手詰まりは、探索が合法手の有無で判定します。詰みの点は個体数の評価より常に大きいので、詰みを避けてから個体数を増やします。

## 段階・時間方針・適応リスク（#325 段12）

- 段階（`phase_of`）: 手数が 24 以下なら序盤、盤上の玉以外の駒が 12 以下なら終盤、それ以外は中盤です（#325 仮の値）。
- 深さ: 基準の深さに、序盤 −1、中盤 0、終盤 +1 を加えます（下限 1）。参照変種は段階で変えません。
- 時間: 時間の基準（`time_budget_ms`）に、序盤 50%、中盤 100%、終盤 150% を掛けます（#325 仮の値）。時間の基準が空なら時間制限はありません。A/B 対局はノード上限で比べます（再現性のため）。時間の実測は未実施です。
- 適応リスク（`adaptive_correction_percent`）: 個体数の差が +2 以上なら補正 0％（個体数を守る）、−2 以下なら 50％（駒価値も見る）、それ以外は 20％です（#325 仮の値）。

## 学習型（Population Forecast、#325 段10・段11）

- 特徴（8個、固定順）: 自軍の盤上の数、自軍の持ち駒、相手の盤上の数、相手の持ち駒、捕獲の候補数、玉の王手、駒価値の差（千点単位）、手数（百手単位）。`forecast_features` が C++ と学習データの両方で同じ値を作ります。
- 出力（4個）: k 手先の自軍の個体数、k 手先の相手の個体数、増加の確率（logit）、崩壊の確率（logit）。k は 4 手です（#325 仮の値）。崩壊は「k 手先に自軍の個体数が 3 以上減る」です。
- モデル: ReLU の1隠れ層 MLP。隠れ層の幅は 64（#325 仮の値。第2回の選択による）。重みはテキスト形式で保存し、C++ が推論します。正規化と出力の倍率は重みに畳み込むので、推論に追加の処理はありません。
- 形式: `sakeyoi_forecast_v1`（絶対値の予測、第1回）と `sakeyoi_forecast_v2`（現在値からの増減の予測、第2回以降）の2種類です。v2 は推論時に、現在の盤上と持ち駒の数を予測に足して絶対値にします。採用したモデルは v2 です（`tools/population/learning/forecast_model_v2.txt`、指標は `forecast_model_v2_metrics.json`）。
- 損失: 増減の予測には L1（平均絶対誤差）を使います。第2回の MSE は、増減の外れ値に引きずられて持続予測に勝てませんでした（後の「学習の結果」を参照）。
- 学習器: `tools/learning_core`（origin の `claude/learning-core` から取り込み）の `device.resolve_device` で GPU を自動判定し、無ければ CPU で動かします。checkpoint は `learning_core.trainer.save_checkpoint` で保存します。
- データ生成: `kadoka_population_dataset` が、25％は合法手からランダム、75％は1手読みの個体数 greedy で指して局を作ります（最大 150 手）。手番側の視点で、k 手先の個体数と増減のラベルを JSON Lines に書きます。
- 検証の分割: 局の識別子（ファイル番号と局番号）が 5 の倍数の局を検証に使い、残りを学習に使います。
- 学習の入力（特徴量 8 個）は第2回でも変えていません。特徴を変えるには C++ の形式も変える必要があるため、今回は目標の表し方（絶対値→増減）、損失、幅、データ量、エポック数だけを変えました（特徴の変更は未実施。依存: #325 の後続）。

## 学習と数値の扱い（#325 主担当の決定）

- 学習するのは学習型の評価（Population Forecast）だけです。学習は `tools/population/learning` で、人が起動する外部の実行として行います。学習の結果は重みのファイルとして固定し、対局の実行中には更新しません。
- 学習のない変種（駒の個体数の評価、捕獲の探索、PVS、適応リスク、時間方針）は、固定の規則と探索で動きます。リーグ対局の結果から数値（既定値、閾値、係数）を調整する入口は設けません。数値を変える場合は、設計書と既定値を人が書き換えます。
- 学習型の重みの更新も、リーグ対局の結果から自動で行いません。更新は、事前登録した方法で評価し、主担当が採否を決めます。
- 承認: 主担当 / 承認日: 2026-12-22

## 事前登録（実行前に決めた検証の方法、#325）

### 第2回の事前登録（現在有効。最終の判定に使う）

第1回の判定が不合格だったため、第2回の方法を、最終の評価を行う前に次のとおり登録します。

1. 学習の構成: 学習データは `forecast_seed1_500`（500 局）と `forecast_seed2_3000`（3000 局）です。構成は5通り（絶対値・残差、MSE・L1、幅 32・64、エポック 30・100）を試し、学習データの中の検証（局の番号の 5 の倍数）の MAE で選びます。
1. 最終の判定: 選んだ構成を、学習に一度も使っていない `forecast_seed3_1000_eval`（1000 局、約 14 万サンプル）で評価します。判定は「予測の MAE が持続予測の MAE より小さいか」です。
1. A/B 対局: 比較の相手は駒価値評価（深さ 2、ノード上限 20000）です。各変種は 100 局、先後を交互にします。上限は 120 手です。
1. 実時間の A/B: 調整した時間方針の変種（PVS・深さ 3・適応リスク、1 手 50ms、段階ごとに 50%・100%・150%。#325 仮の値）を、同じ時間（50ms）の駒価値評価と 100 局で比べます。ノード上限は外します。
1. 監査: 各変種の対局中の個体数の平均差（avg_advantage）が正であることを、個体数を主目的とする条件の最低限として見ます。勝率は参考です。
1. 結論に使う数: 100 局以上の結果だけを結論に使います。

### 第1回の事前登録（参考。不合格の記録）

以下は第1回の方法です。結果は後の「学習と A/B の結果」に記録します。

1. 予測モデル: データは `forecast_seed1_500`（500 局、seed 1、約 7 万サンプル）。学習は 30 エポック、seed 1、device は auto。判定は「検証の個体数の予測誤差（自軍と相手の平均絶対誤差）が、今の値をそのまま使う持続予測の誤差より小さいか」です。増加と崩壊の正解率は報告しますが、判定には使いません。
1. A/B 対局: 比較の相手は通常の駒価値評価（`MaterialEvaluator`、深さ 2、ノード上限 20000）です。各変種は 20 局、先後を交互にします。上限は 120 手（#325 仮の値）で、上限に達したら駒価値の差の符号で勝敗を決めます。手番側が合法手を持たなければ、その側の負けです。変種は greedy、ab_d2、pvs_d3、adaptive_pvs_d3、（モデルがあれば）learned_pvs_d2 です。
1. 公式の判定（Issue の「通常の駒得AIへ近づいただけになっていないか」の監査）: 各変種の対局中の個体数の平均差（avg_advantage）が正であることを、個体数を主目的とする条件の最低限として見ます。勝率は報告します。
1. 判定に使わない値: 対局の数が少ないため、勝率の差は統計的な結論ではありません。

## 対応表（Issue の項目 → 実装箇所）

| Issue の項目                        | 実装箇所                                                                                                                             | テスト・検証                                                                                                                 | 状態                                                                                 |
| -------------------------------- | -------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------- |
| 公式AI manifest「酒酔いアメーバ」           | `make_manifest`、`manifest_json`、`registered_sakeyoi_participants`（公式の個体）                                                         | `test_engine_identity_phase_and_variants`、`test_registration_connects_to_participant_registry`                         | 部分（manifest と Registry の個体は作る。公式の掲載は未確定。依存: #323、#205）                             |
| board+hand population accounting | `count_side_population`                                                                                                          | `test_startpos_counts_each_side_once`、`test_board_and_hand_are_not_double_counted`                                     | 達成                                                                                 |
| Pure population evaluator        | `PopulationEvaluator`                                                                                                            | `test_population_evaluator_counts_difference`                                                                          | 達成                                                                                 |
| capture/recapture analysis       | `analyze_move`、`count_capture_moves`                                                                                             | `test_capture_adds_one_and_recapture_is_reported`                                                                      | 達成                                                                                 |
| capture-chain analysis           | `capture_chain_length`（連鎖の長さ）、`own_capture_frontier`、`opponent_capture_options`                                                  | `test_capture_chain_and_lifecycle`                                                                                     | 達成                                                                                 |
| Population Search                | `pvs_search`（PVS）、`PopulationSearch::search`（αβ）、`select_pure_count_greedy`                                                      | `test_pvs_matches_alpha_beta_scores`、`test_pure_count_greedy_takes_capture`、`test_population_search_sees_recapture`    | 達成                                                                                 |
| terminal safety                  | 評価値の上限、探索の詰み優先、`KingAwarePopulationEvaluator`（玉安全点、既定は無効）                                                                        | `test_population_search_prefers_mate_over_population`、`test_pvs_matches_alpha_beta_scores`、`test_king_aware_evaluator` | 達成（王の位置の評価は実装。既定の割合は 0％で無効。#325 仮の値）                                               |
| telemetry                        | `PopulationTelemetry`、`TraceStep`、`summarize_trace`                                                                              | `test_telemetry_fields_are_separated`、`test_failure_taxonomy_rules`                                                    | 達成                                                                                 |
| failure taxonomy                 | `classify_failures`、`FailureKind`、`failure_kind_name`                                                                            | `test_failure_taxonomy_rules`                                                                                          | 達成（閾値は #325 の仮の値）                                                                  |
| League participant               | `make_participant`（ParticipantRegistry の個体、ID は sha256）、`register_sakeyoi_participants`、`manifest_json` の `participant_identity` | `test_registration_connects_to_participant_registry`                                                                   | 部分（Registry への登録と検証は実装。League の対局予定・Rating への登録は未確定。依存: #323 League 登録、#205 参加者登録） |
| checkpoint/config identity       | `config_identity`、`SakeyoiEngine::identity`、学習型の重みの digest（FNV-1a）                                                               | `test_engine_identity_phase_and_variants`                                                                              | 達成（学習の checkpoint は `learning_core.trainer.save_checkpoint` で保存）                   |
| #323 integration                 | `LeagueMetrics`、`matchup_matrix`、`GameRecord`（GUI の入力形式）                                                                         | `test_training_record_and_league_metrics`                                                                              | 部分（GUI と表示は未実装。依存: #323）                                                           |
| Pure/Reference variants          | `reference_variants`（pure_piece_population_maximizer_v1、pure_capture_growth_search_v1）、`registered_sakeyoi_participants`         | `test_engine_identity_phase_and_variants`、`test_registration_connects_to_participant_registry`                         | 部分（名前と定義、ParticipantRegistry への登録は実装。League 側の参照の確定は未確定。依存: #317）                  |

## 完了条件の状態（Issue の完了条件 13 件）

数は実数です。達成 9 件、部分 4 件、未達 0 件です。全 13 件は達成していないため、この Issue は「完了」ではありません。

| 完了条件                             | 状態  | 理由と依存                                                                                                       |
| -------------------------------- | --- | ----------------------------------------------------------------------------------------------------------- |
| 公式AI manifest「酒酔いアメーバ」           | 部分  | manifest と Registry の個体（ID 付き）は作成。公式の掲載は未確定（依存: #323、#205）                                                  |
| board+hand population accounting | 達成  | 二重計上なしのテストあり                                                                                                |
| Pure population evaluator        | 達成  | `PopulationEvaluator`                                                                                       |
| capture/recapture analysis       | 達成  | `analyze_move`                                                                                              |
| capture-chain analysis           | 達成  | `capture_chain_length`（連鎖の長さ）                                                                               |
| Population Search                | 達成  | PVS、αβ、greedy                                                                                               |
| terminal safety                  | 達成  | 詰み優先、評価値の上限、玉安全点（既定は無効）                                                                                     |
| telemetry                        | 達成  | `PopulationTelemetry`、`summarize_trace`。League 向けの表示は依存 #323                                                |
| failure taxonomy                 | 達成  | 8 分類、閾値は #325 の仮の値                                                                                          |
| League participant               | 部分  | ParticipantRegistry への登録と検証（`register_sakeyoi_participants`）は実装。League の対局予定・Rating への登録は未確定（依存: #323、#205） |
| checkpoint/config identity       | 達成  | `config_identity`、学習型の digest                                                                               |
| #323 integration                 | 部分  | 指標と入力形式は実装。GUI は未実装（依存: #323）                                                                               |
| Pure/Reference variants          | 部分  | 名前と定義、Registry への登録は実装。公式の参照としての確定は未確定（依存: #317）                                                            |

### 学習の結果（第2回。現在の結果）

- 学習器: `tools/learning_core`。GPU は検出されず（CUDA 利用不可）、CPU で実行しました（fallback_reason: CUDA が使えません）。
- 学習の速さ: 1 スレッドと非正規化数の 0 化で、1 エポックが約 70 秒から 1 秒未満になりました（`torch.set_num_threads(1)`、`torch.set_flush_denormal(True)`）。
- 構成の比較（学習データ: seed1 500 局 + seed2 3000 局。学習データの中の検証、局番号の 5 の倍数。持続予測の MAE 0.6889）:

| 構成                     | 検証 MAE（モデル） | 判定  |
| ---------------------- | ----------- | --- |
| 絶対値・MSE・幅 32・30 エポック   | 0.7094      | 不合格 |
| 増減・MSE・幅 32・30 エポック    | 0.7101      | 不合格 |
| 増減・L1・幅 32・30 エポック     | 0.6621      | 合格  |
| 増減・L1・幅 64・30 エポック（選択） | 0.6584      | 合格  |
| 増減・L1・幅 32・100 エポック    | 0.6607      | 合格  |

- 選んだ構成（増減・L1・幅 64・30 エポック）を、学習に使わない seed3 の 1000 局（145,918 サンプル）で評価しました。判定は事前登録の第2回の方法に従います。モデルの MAE は 0.6543、持続予測の MAE は 0.6879 で、**合格**です。増加の正解率は 0.7484（多数派 0.7111）です。
- 第1版（seed1 500 局、絶対値、MSE、幅 32、30 エポック）は、持続予測 0.6982 に対して 0.7178 で不合格でした。
- 特徴量（8 個）は変えていません（後の「残りの未実施」を参照）。

### 対局の結果（100 局、事前登録の第2回）

基準は駒価値評価（深さ 2、ノード上限 20000）です。各変種 100 局、先後を交互にし、上限 120 手で駒価値の差により判定しました。

| 変種                      | 勝   | 分   | 負   | 勝率   | avg_advantage | ahead | lost_while_ahead |
| ----------------------- | --- | --- | --- | ---- | ------------- | ----- | ---------------- |
| greedy                  | 0   | 50  | 50  | 0.25 | -1.69         | 0     | 0                |
| ab_d2                   | 0   | 50  | 50  | 0.25 | -2.69         | 0     | 0                |
| pvs_d3                  | 0   | 50  | 50  | 0.25 | +0.69         | 50    | 50               |
| adaptive_pvs_d3         | 50  | 50  | 0   | 0.75 | +0.78         | 50    | 0                |
| learned_pvs_d2（第1版の学習項） | 0   | 100 | 0   | 0.50 | 0             | 0     | 0                |
| learned_pvs_d2（現在の評価）   | 0   | 100 | 0   | 0.50 | 0             | 0     | 0                |

- 監査（avg_advantage > 0）: pvs_d3、adaptive_pvs_d3 は通過。greedy、ab_d2 は不合格。learned_pvs_d2 は 0 で不合格です。
- learned_pvs_d2: 100 局すべて個体数が変わりませんでした。直接の確認では、学習型は捕獲のある局面では捕獲を選ぶことを確かめています（個体数の差は正確な値を使う）。一方で、対局中に接触が起きず、個体数の変化が無いまま上限に達しました。学習型の評価は、この対局の条件では個体数の優位を作れていません。したがって学習型の評価は既定に使いません。「学習の完了」とは書きません。
- 結論に使う数は 100 局です。勝率の差は、個体数の優位を示す結論には使っていません（事前登録 6）。

### 実時間の A/B（1 手 50ms、100 局、事前登録の第2回の 4）

- 比較: 調整した時間方針の変種（PVS・深さ 3・適応リスク、段階ごとに 50%・100%・150% の時間、上限 50ms）対 駒価値評価（同じ 50ms の時間上限、ノード上限なし）。
- 結果: 勝 0、分 50、負 50、勝率 0.25、avg_advantage +0.083、ahead 50、lost_while_ahead 50、lead_conversion 0。
- 解釈: 監査（avg > 0）は通過しましたが、先行した 50 局すべてで負けました。先行を保つ時間方針はまだ有効に働いていません。時間管理は「実時間で測った」段階ですが、完了条件の判定には使えない結果です（依存: #325 の後続）。
- 注意: 100 局の実時間は 143 秒で終わりました。1 手の時間上限に届かない手が多かったと推定しますが、手ごとの時間は計測していません。

### 残りの未実施

- 学習の特徴量の変更（C++ の形式変更を伴う）は未実施です。
- 学習型の評価の改善（先行を保つ、接触を作る）は未実施です（依存: #325 の後続）。
- League の対局予定・Rating への登録（依存: #323、#205）と、Pure/Reference の公式の参照の確定（依存: #317）は未実施です。
- 駒の犠牲の採算の実対局への接続は、依存 #323 の GUI 記録に依存します（未接続）。
- 学習データは `kadoka_population_dataset` が `<out>.training.jsonl`（TrainingRecord 形式）も書きます。

## 王の位置

- 探索は詰みと手詰まりを優先します。`KingAwarePopulationEvaluator` は、玉の安全点の差に `king_safety_percent` を掛けて個体数の評価に加えます。既定値は 0％（無効）で、有効化の値は #325 の仮の値です。A/B の結果は既定値（無効）のものです。

## コードレビュー指摘への判断（#325）

コードレビューの指摘 7 件への対応と、退けた案を記録します。

1. 探索の最善手（`pvs_search`）: 深さ1が上限で打ち切られても、読めた最善手か合法手の先頭を返します。退けた案: 打ち切りを無視して深さ1を完了させる（ノード上限の意味が崩れるため）。退けた案: 手が無いものとして扱う（対局で手が無い扱いになるため）。
1. 平均の優勢（`match_main`）: 対象の手番数（先手は (plies+1)/2、後手は plies/2）で割ります。手番が無ければ 0 です。退けた案: 全手数で割る（手番側の平均と噛み合わないため）。手番の記録は指す前に行い、指した手数と手番数を一致させます（手が返らない時だけ挙動が変わります）。
1. identity（`config_identity`）: 使わない項を `none` と書きます。greedy は評価器と玉安全を、学習型の探索は玉安全を使わないため、それらを none にします。退けた案: `validate_config` で組み合わせを拒否する（参照変種の定義と既存の呼び出しを壊す範囲が広いため）。greedy の深さ・時間・ノード上限は identity に残しています（後続で見直す項目）。
1. 玉安全の既定（`kDefaultKingSafetyPercent`）: 0％（無効）にして、設計書の記述と一致させます。退けた案: 10 のまま設計書を直す（A/B の結果を既定の無効の前提で報告しているため）。
1. checkpoint の名前（`trainer.py`）: `checkpoint.pt` にします（中身は torch.save 形式）。退けた案: 中身を npz 形式に変える（既存の保存・読込みの実装を変えるため）。
1. 学習データの特徴量（`dataset_main`）: 有効数字17桁で書く `forecast_features_text` を使い、テストで検証します。退けた案: `out.precision(17)` だけにする（書き出しを単体で検証できないため。出力の桁数は同じです）。
1. 学習型の評価器（`SakeyoiEngine`）: 生成時に一度作って `learned_` に保持します。退けた案: 参照で持つ（モデルの寿命を呼び出し側に負わせるため）。

## 検証

- テスト: `kadoka_sakeyoi_ameba_test`（tests/sakeyoi_ameba_test.cpp）。
- 学習データ: `kadoka_population_dataset`（tools/population/app/dataset_main.cpp）。
- A/B 対局: `kadoka_population_match`（tools/population/app/match_main.cpp）。
- 学習: `tools/population/learning/train_forecast.py`（`tools/learning_core` を使う）。
