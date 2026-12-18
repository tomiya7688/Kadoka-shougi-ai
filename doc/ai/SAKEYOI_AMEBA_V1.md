# 酒酔いアメーバ v1（Issue #325）

## 要約

- 目的: 自軍が利用できる駒の個体数（盤上の自駒と自分の持ち駒の合計）を主目的にする公式AI「酒酔いアメーバ」です。
- 状態: 実装中。個体数の集計、個体数評価、捕獲・取り返しの分析、PVS と αβ の Population 探索、1手読みの greedy（比較の基準）、時間方針と適応リスク、学習型の Population Forecast（学習器 `tools/learning_core` を使用）、telemetry、失敗分類、League 指標、identity と manifest の材料を実装しました。League の登録と #323 の GUI 連携は登録方式が未確定のため未達です。完了条件の実数は「完了条件の状態」の節に書きます。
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
- 学習型の評価（`LearnedPopulationEvaluator`）は、予測の個体数の差に 100 を掛け、崩壊の確率を 50 倍で減点し、増加の確率を 50 倍で加点します（係数はすべて #325 の仮の値）。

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
- モデル: 隠れ層 32、ReLU の1隠れ層 MLP（#325 仮の値）。重みはテキスト形式（`sakeyoi_forecast_v1`）で保存し、C++ が推論します。正規化と出力の倍率は重みに畳み込むので、推論に追加の処理はありません。
- 学習器: `tools/learning_core`（origin の `claude/learning-core` から取り込み）の `device.resolve_device` で GPU を自動判定し、無ければ CPU で動かします。checkpoint は `learning_core.trainer.save_checkpoint` で保存します。
- データ生成: `kadoka_population_dataset` が、25％は合法手からランダム、75％は1手読みの個体数 greedy で指して局を作ります（最大 150 手）。手番側の視点で、k 手先の個体数と増減のラベルを JSON Lines に書きます。
- 検証の分割: 局の識別子（ファイル番号と局番号）が 5 の倍数の局を検証に使い、残りを学習に使います。

## 事前登録（実行前に決めた検証の方法、#325）

実行結果を見る前に、次の方法を決めて登録します。結果を見てから方法を変えた場合は、その旨を結果の節に書きます。

1. 予測モデル: データは `forecast_seed1_500`（500 局、seed 1、約 7 万サンプル）。学習は 30 エポック、seed 1、device は auto。判定は「検証の個体数の予測誤差（自軍と相手の平均絶対誤差）が、今の値をそのまま使う持続予測の誤差より小さいか」です。増加と崩壊の正解率は報告しますが、判定には使いません。
2. A/B 対局: 比較の相手は通常の駒価値評価（`MaterialEvaluator`、深さ 2、ノード上限 20000）です。各変種は 20 局、先後を交互にします。上限は 120 手（#325 仮の値）で、上限に達したら駒価値の差の符号で勝敗を決めます。手番側が合法手を持たなければ、その側の負けです。変種は greedy、ab_d2、pvs_d3、adaptive_pvs_d3、（モデルがあれば）learned_pvs_d2 です。
3. 公式の判定（Issue の「通常の駒得AIへ近づいただけになっていないか」の監査）: 各変種の対局中の個体数の平均差（avg_advantage）が正であることを、個体数を主目的とする条件の最低限として見ます。勝率は報告します。
4. 判定に使わない値: 対局の数が少ないため、勝率の差は統計的な結論ではありません。

## 対応表（Issue の項目 → 実装箇所）

| Issue の項目 | 実装箇所 | テスト・検証 | 状態 |
| ------------ | -------- | ------------ | ---- |
| 公式AI manifest「酒酔いアメーバ」 | `make_manifest`、`manifest_json`、`kSakeyoiAmebaId`、`kSakeyoiAmebaName` | `test_engine_identity_phase_and_variants` | 部分（manifest の内容は作る。公式登録は未確定。依存: #323、#205） |
| board+hand population accounting | `count_side_population` | `test_startpos_counts_each_side_once`、`test_board_and_hand_are_not_double_counted` | 達成 |
| Pure population evaluator | `PopulationEvaluator` | `test_population_evaluator_counts_difference` | 達成 |
| capture/recapture analysis | `analyze_move`、`count_capture_moves` | `test_capture_adds_one_and_recapture_is_reported` | 達成 |
| capture-chain analysis | `capture_chain_length`（連鎖の長さ）、`own_capture_frontier`、`opponent_capture_options` | `test_capture_chain_and_lifecycle` | 達成 |
| Population Search | `pvs_search`（PVS）、`PopulationSearch::search`（αβ）、`select_pure_count_greedy` | `test_pvs_matches_alpha_beta_scores`、`test_pure_count_greedy_takes_capture`、`test_population_search_sees_recapture` | 達成 |
| terminal safety | 評価値の上限、探索の詰み優先、`KingAwarePopulationEvaluator`（玉安全点、既定は無効） | `test_population_search_prefers_mate_over_population`、`test_pvs_matches_alpha_beta_scores`、`test_king_aware_evaluator` | 達成（王の位置の評価は実装。既定の割合は 0％で無効。#325 仮の値） |
| telemetry | `PopulationTelemetry`、`TraceStep`、`summarize_trace` | `test_telemetry_fields_are_separated`、`test_failure_taxonomy_rules` | 達成 |
| failure taxonomy | `classify_failures`、`FailureKind`、`failure_kind_name` | `test_failure_taxonomy_rules` | 達成（閾値は #325 の仮の値） |
| League participant | 未実装（登録の入口は `manifest_json` の `participant_identity`） | なし | 未達（依存: #323 League 登録、#205 参加者登録。登録方式は未確定のため未設計） |
| checkpoint/config identity | `config_identity`、`SakeyoiEngine::identity`、学習型の重みの digest（FNV-1a） | `test_engine_identity_phase_and_variants` | 達成（学習の checkpoint は `learning_core.trainer.save_checkpoint` で保存） |
| #323 integration | `LeagueMetrics`、`matchup_matrix`、`GameRecord`（GUI の入力形式） | `test_training_record_and_league_metrics` | 部分（GUI と表示は未実装。依存: #323） |
| Pure/Reference variants | `reference_variants`（pure_piece_population_maximizer_v1、pure_capture_growth_search_v1） | `test_engine_identity_phase_and_variants` | 部分（名前と定義は実装。レジストリへの登録は未確定。依存: #317） |

## 完了条件の状態（Issue の完了条件 13 件）

数は実数です。達成 9 件、部分 3 件、未達 1 件です。全 13 件は達成していないため、この Issue は「完了」ではありません。

| 完了条件 | 状態 | 理由と依存 |
| -------- | ---- | ---------- |
| 公式AI manifest「酒酔いアメーバ」 | 部分 | manifest の内容は実装。公式登録は未確定（依存: #323、#205） |
| board+hand population accounting | 達成 | 二重計上なしのテストあり |
| Pure population evaluator | 達成 | `PopulationEvaluator` |
| capture/recapture analysis | 達成 | `analyze_move` |
| capture-chain analysis | 達成 | `capture_chain_length`（連鎖の長さ） |
| Population Search | 達成 | PVS、αβ、greedy |
| terminal safety | 達成 | 詰み優先、評価値の上限、玉安全点（既定は無効） |
| telemetry | 達成 | `PopulationTelemetry`、`summarize_trace`。League 向けの表示は依存 #323 |
| failure taxonomy | 達成 | 8 分類、閾値は #325 の仮の値 |
| League participant | 未達 | 登録方式が未確定（依存: #323、#205） |
| checkpoint/config identity | 達成 | `config_identity`、学習型の digest |
| #323 integration | 部分 | 指標と入力形式は実装。GUI は未実装（依存: #323） |
| Pure/Reference variants | 部分 | 名前と定義は実装。レジストリ登録は未確定（依存: #317） |

### 学習と A/B の結果（#325）

- 学習器: `tools/learning_core` を使用しました。GPU は検出されず（`nvidia-smi` で GPU なし、CUDA 利用不可）、CPU で実行しました（fallback_reason: CUDA が使えません）。GPU 未確認の状態は、この実行では CPU です。
- 予測モデル（事前登録 1）: 検証 14654 サンプル。モデルの MAE 0.7178、持続予測の MAE 0.6982。事前登録の判定（モデルが持続予測より小さい）は**不合格**です。増加の正解率は 0.7311（多数派 0.7081）、崩壊の正解率は 1.0 ですが、データに崩壊が無いため判定の価値はありません（#325）。学習型の評価は実装済みですが、既定の評価としては使いません。
- A/B 対局（事前登録 2、各 20 局、基準は駒価値評価の深さ 2）:

| 変種 | 勝 | 分 | 負 | 勝率 | avg_advantage | lost_while_ahead |
| ---- | -- | -- | -- | ---- | ------------- | ---------------- |
| greedy | 0 | 10 | 10 | 0.25 | -1.69 | 0 |
| ab_d2 | 0 | 10 | 10 | 0.25 | -2.69 | 0 |
| pvs_d3 | 0 | 10 | 10 | 0.25 | +0.69 | 10 |
| adaptive_pvs_d3 | 10 | 10 | 0 | 0.75 | +0.78 | 0 |
| learned_pvs_d2 | 10 | 0 | 10 | 0.50 | +0.17 | 0 |

- 事前登録 3（監査）: avg_advantage が正の変種は pvs_d3、adaptive_pvs_d3、learned_pvs_d2 です。greedy と ab_d2 は負です。
- 注意: 対局数は各 20 局で、勝率の差は統計的な結論ではありません（事前登録 4）。pvs_d3 は個体数を先行した局のうち 10 局で負けており（lost_while_ahead）、時間の制限ではなくノード上限で比べた結果です。

### 残りの実装上の注意

- 時間管理は設定と段階の式を実装しましたが、実時間での A/B は未実施です（A/B はノード上限）。
- 学習データは `kadoka_population_dataset` が `<out>.training.jsonl`（TrainingRecord 形式）も書きます（500 局で 74,422 行）。
- 駒の犠牲の採算（sacrifice ROI）は、駒種ごとの集計関数を接続口として実装しました。実対局の入力は依存 #323 の GUI 記録に依存します（未接続）。

## 王の位置

- 探索は詰みと手詰まりを優先します。`KingAwarePopulationEvaluator` は、玉の安全点の差に `king_safety_percent` を掛けて個体数の評価に加えます。既定値は 0％（無効）で、有効化の値は #325 の仮の値です。A/B の結果は既定値（無効）のものです。

## 検証

- テスト: `kadoka_sakeyoi_ameba_test`（tests/sakeyoi_ameba_test.cpp）。
- 学習データ: `kadoka_population_dataset`（tools/population/app/dataset_main.cpp）。
- A/B 対局: `kadoka_population_match`（tools/population/app/match_main.cpp）。
- 学習: `tools/population/learning/train_forecast.py`（`tools/learning_core` を使う）。
