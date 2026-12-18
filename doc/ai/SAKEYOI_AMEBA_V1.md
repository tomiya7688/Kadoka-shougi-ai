# 酒酔いアメーバ v1（Issue #325）

## 要約

- 目的: 自軍が利用できる駒の個体数（盤上の自駒と自分の持ち駒の合計）を主目的にする公式AI「酒酔いアメーバ」の第1段です。
- 状態: 部分実装。個体数の集計、個体数評価、捕獲・取り返しの分析、Population 探索、telemetry、失敗分類を実装しました。公式AIの manifest、League 参加、#323 連携、学習版（Forecast・learned evaluator）は未達です。完了条件の達成状況は「完了条件の状態」の節に書きます。
- 最終確認日: 2026-12-18
- 親ページ: [設計書の目次](../README.md)
- 関連: #205（親）、#317（Pure/Reference 候補）、#323（League GUI）、#325（本件）

## 背景と範囲

- 解決する問題: 通常の駒得 AI は駒価値の総量を最大化します。酒酔いアメーバは、駒の数そのものを主要な目的として評価し、捕獲と個体数の維持を読みます。
- 対象: 個体数の集計、個体数評価関数、1手の捕獲・取り返しの分析、個体数評価を葉に使う αβ 探索、1手読みの個体数 greedy、telemetry、失敗分類。
- 対象外（本段では未実装）: 公式AIの manifest 登録、League 参加者の登録、#323 の GUI、学習版の評価関数と Population Forecast、時間管理、学習データの TrainingRecord への保存。

## 個体数の定義

- 個体数は、盤上の自駒（玉を除く）と自分の持ち駒（全種類の合計）の和です。
- 盤上と持ち駒は別々に記録します。打ちは持ち駒から盤上への移動なので、個体数は変わりません。盤上と持ち駒の二重計上は禁止です（テスト: `test_board_and_hand_are_not_double_counted`）。
- 玉は捕獲されない駒なので個体数に数えません。この扱いは #325 の仮の値です。

## 評価関数

```
Score = per_piece * (own_population - enemy_population)
        + (piece_value_correction_percent / 100) * material_margin    （補正が有効な場合のみ）
```

- `PopulationEvaluator` は、手番側の視点のスコアを返します。`per_piece` の既定値は 100、補正の割合の既定値は 0 です（純粋な個体数）。
- 評価値は ±`kPopulationScoreLimit`（100000）で挟みます。詰みの基準点（1000000）より十分小さいので、個体数の評価が詰みや勝敗より上に出ません。
- 設定の identity は `sakeyoi_ameba_v1/per_piece=100/piece_value_correction_percent=0` の形式です（`population_config_identity`）。

## 既定値（#325 仮の値）

設計で決まらない値は、近い既存の値を参考にした仮の値です。変更は設計書とテストを同時に更新します。

| 名前 | 値 | 根拠 | 依存 |
| ---- | -- | ---- | ---- |
| kDefaultPerPieceWeight | 100 | 既存の駒価値（歩100）と同じ桁。#325 | #325 |
| kPopulationScoreLimit | 100000 | 詰みの基準点より十分小さい値。#325 | #325 |
| kDefaultPieceValueCorrectionPercent | 0 | 純粋な個体数が既定。#325 | #325 |
| kCollapseDropPieces | 3 | 1手で3個体以上減れば崩壊とみなす。#325 | #325 |
| kHoardingMinHand / kHoardingWindow | 6 / 20 | 持ち駒が6以上のまま20手続けば退化の候補。#325 | #325 |
| kStagnationWindow | 30 | 30手捕獲が無ければ停滞。#325 | #325 |
| kAheadMarginPieces | 2 | 個体数で2以上多ければ先行。#325 | #325 |
| kValueBlindnessMaterial | 1000 | 駒価値で飛車1枚分の不足で価値の盲目を疑う（既存の駒価値表の飛の値）。#325 | #325 |

## 捕獲・再捕獲の分析

`analyze_move` は、合法手1手について次の値を返します。

- `is_capture` と `captured_type`: 取る手か、取る駒の種類。
- `own_population_delta` と `enemy_population_delta`: 着手直後の増減（捕獲で +1 と -1）。
- `recapturable`: 相手が次の手で、動かした駒のある升を取り返せるか。
- `opponent_capture_options`: 着手後に相手が取れる手の数（脅威の数）。
- `own_capture_frontier`: 着手前に手番側が取れる手の数（捕獲の候補の数）。

合法でない着手は `std::invalid_argument` で拒否します。複数手先の捕獲連鎖は、Population 探索（深さ2以上）が読みます。連鎖の長さを直接数える指標は未実装です。

## Population 探索と比較の基準

- `PopulationSearch::search` は、`AlphaBetaSearch` に `PopulationEvaluator` を渡して実行します。深さ・ノード数・時間の上限は `SearchOptions` で指定します。
- `PopulationSearch::select_pure_count_greedy` は、着手後の個体数の差が最大の手を1手読みで選びます。同点は合法手の生成順で先に出た手を選ぶので、結果は決定的です。これは比較の基準であり、公式AIの本体には使いません。
- 比較の7種（Issue の A/B 項目）の対応は次のとおりです。
  1. pure count greedy: `select_pure_count_greedy`。
  2. count + shallow reply: `PopulationSearch::search` を深さ2で実行。
  3. Population Alpha-Beta: `PopulationSearch::search`（既定の深さ3）。
  4. population + small piece value: `piece_value_correction_percent` を 0 より大きくした設定。A/B の実行は #323 に依存します。
  5. learned Population Forecast: 未実装（依存: 学習器の取り込み、#325 の学習段）。
  6. adaptive risk: 未実装（依存: #325 の時間管理段）。
  7. normal material evaluator baseline: 既存の `alpha_beta::MaterialEvaluator`。

## 終局の扱い

- 詰みと手詰まりは、探索が合法手の有無で判定します（`negamax` の既存の処理）。詰みの点は個体数の評価より常に大きいので、詰みを避けてから個体数を増やします。
- テスト `test_population_search_prefers_mate_over_population` は、金を動かせば詰む局面で、個体数より詰みが優先されることを確かめます。
- 深さの外側の詰み（探索の深さを超える王の危険）は、この段では扱いません（#325 の王の安全の段で扱う）。

## telemetry と失敗分類

- `PopulationTelemetry` は、盤上の自駒数・持ち駒数・自軍の個体数・相手の個体数・1手の増減を分けて保持します。
- `TraceStep` は、1手分の telemetry、駒価値の差、捕獲の有無、玉の王手の有無を保持します。1つの trace には1人の手番側の手だけを並べます。
- `classify_failures` は、失敗分類の8種（DRUNK_CAPTURE、POPULATION_COLLAPSE、BAD_TRADE、KING_NEGLECT、HOARDING、FALSE_GROWTH、VALUE_BLINDNESS、GROWTH_STAGNATION）を trace から判定します。閾値は上の表の仮の値です。
- `summarize_trace` は、平均・最大・最後の個体数、先行の差、捕獲の数、取り返されなかった捕獲の割合、100手あたりの増減を返します。
- `is_lost_while_population_ahead` は、個体数で先行しながら負けた対局を判定します（「駒数では勝っているのに負ける」失敗の可視化）。

## 対応表（Issue の項目 → 実装箇所）

| Issue の項目 | 実装箇所 | テスト | 状態 |
| ------------ | -------- | ------ | ---- |
| 公式AI manifest「酒酔いアメーバ」 | `kSakeyoiAmebaId`、`kSakeyoiAmebaName`（識別子と名前のみ） | なし | 未達（manifest の登録は未実装。依存: 公式AI登録の仕組み #205, #317） |
| board+hand population accounting | `count_side_population`（population.hpp） | `test_startpos_counts_each_side_once`、`test_board_and_hand_are_not_double_counted` | 達成 |
| Pure population evaluator | `PopulationEvaluator`（per_piece 重み、補正 0 が既定） | `test_population_evaluator_counts_difference` | 達成（名前付きの Pure 版の登録は未達、依存 #317） |
| capture/recapture analysis | `analyze_move`、`count_capture_moves`（capture_analysis.hpp） | `test_capture_adds_one_and_recapture_is_reported`、`test_illegal_move_is_rejected` | 達成 |
| capture-chain analysis | `own_capture_frontier`、`opponent_capture_options` | 上と同じ | 部分（連鎖の長さを直接数える指標は未実装。依存: 学習段の Forecast #325） |
| Population Search | `PopulationSearch::search`（αβ）、`select_pure_count_greedy` | `test_pure_count_greedy_takes_capture`、`test_population_search_sees_recapture` | 部分（PVS は未実装 #325） |
| terminal safety | 評価値の上限、探索の詰み優先 | `test_population_search_prefers_mate_over_population`、`test_empty_candidates_ties_and_side_reversal` | 達成（深さの外の王の危険は未実装 #325） |
| telemetry | `PopulationTelemetry`、`TraceStep`、`summarize_trace`（telemetry.hpp） | `test_telemetry_fields_are_separated`、`test_failure_taxonomy_rules` | 部分（League 向けの指標は未実装。依存 #323） |
| failure taxonomy | `classify_failures`、`FailureKind`、`failure_kind_name` | `test_failure_taxonomy_rules` | 達成（閾値は #325 の仮の値） |
| League participant | 未実装 | なし | 未達（依存: #323、参加者登録 #205） |
| checkpoint/config identity | `population_config_identity` | `test_population_evaluator_counts_difference` | 部分（学習版の checkpoint は未実装。依存: 学習器 #325） |
| #323 integration | 未実装 | なし | 未達（依存: #323） |
| Pure/Reference variants | 比較の関数（greedy、深さ2、αβ、補正） | 上の探索テスト | 部分（名前の登録は未実装。依存 #317） |

## 完了条件の状態（Issue の完了条件 13 件）

- [ ] 公式AI manifest「酒酔いアメーバ」: 未達（依存 #205, #317）
- [x] board+hand population accounting: 達成
- [x] Pure population evaluator: 達成（名前付きの登録は #317 に依存）
- [x] capture/recapture analysis: 達成
- [ ] capture-chain analysis: 部分（連鎖の長さの指標は #325 の後続段）
- [x] Population Search: 達成（PVS は #325 の後続段）
- [x] terminal safety: 達成（深さの外の王の危険は #325 の後続段）
- [ ] telemetry: 部分（League 向けの指標は #323 に依存）
- [x] failure taxonomy: 達成（閾値は仮の値 #325）
- [ ] League participant: 未達（依存 #323）
- [ ] checkpoint/config identity: 部分（学習版の checkpoint は学習器に依存、#325）
- [ ] #323 integration: 未達（依存 #323）
- [ ] Pure/Reference variants: 部分（名前の登録は #317 に依存）

## 実装フェーズ（Issue の15段）の状態

| 段 | 内容 | 状態 |
| -- | ---- | ---- |
| 1 | population counter | 達成 |
| 2 | pure count evaluator | 達成 |
| 3 | capture greedy baseline | 達成（`select_pure_count_greedy`） |
| 4 | shallow recapture awareness | 達成（深さ2の探索。テストで取り返しを確認） |
| 5 | Population Alpha-Beta | 達成（PVS は未実装 #325） |
| 6 | capture-chain evaluator | 部分（frontier と脅威の数まで） |
| 7 | king terminal safety | 部分（詰みの優先まで。深さの外は #325 の後続段） |
| 8 | telemetry | 部分 |
| 9 | League registration | 未達（依存 #323） |
| 10 | Population Forecast | 未達（依存: 学習器の取り込み。main には未取り込み） |
| 11 | learned evaluator | 未達（依存: 学習器の取り込み。GPU は未検出） |
| 12 | time-aware search | 未達（#325 の後続段） |
| 13 | failure mining | 部分（分類器まで。対局群からの抽出は #323 に依存） |
| 14 | #323 integration | 未達（依存 #323） |
| 15 | Pure/Reference registration | 未達（依存 #317） |

## Issue の設計項目の状態

- Score 式: 個体数の項（per_piece）と駒価値補正は実装。w_growth、w_capture_chain、w_population_loss は未実装（依存: #325 の後続段。探索が捕獲と取り返しを読むことで部分的に代替）。
- 「増やす」の定義（盤上・持ち駒・合計・相手・増減の分離）: 達成。
- 捕獲欲求（即時の捕獲、応手後の捕獲、連鎖、取り返し、保持）: 即時の捕獲、取り返し、保持（`retained_after_capture_ratio`）は達成。応手後の捕獲と連鎖は探索の深さで読む（部分）。
- Sacrifice（一時的な減少を許す）: 評価関数は個体数の差だけを見るので、探索は一時的な減少を許します。捨て駒の利益を直接検証するテストは未実装（部分）。
- 王の扱い（詰みを個体数より上）: 達成。王の安全の二次的な評価（位置の評価）は未実装（#325 の後続段）。
- 勝ち方（実戦勝率を最終的な適応度とする）: League の評価（#323）に依存し、未達。
- 学習版（learned evaluator、入力・出力・target）: 未達（依存: 学習器の取り込み）。
- Phase（序盤・中盤・終盤の深さの変更）: 未達（#325 の時間管理の段）。
- Hand hoarding vs deployment: 二重計上の禁止は達成。退化の判定（HOARDING）は達成。
- Identity Tracking（捕獲と打ちの追跡）: 任意の分析用項目のため、本段では未実装。
- Dataset（TrainingRecord への保存）: 未達（学習データの形式は学習段で決める。#325）。
- 指標（League Rating、W/L/D、population lead conversion、matchup matrix）: 未達（依存 #323）。個体数に関する指標（平均・最大・最後の個体数、先行、捕獲数、100手あたりの増減、取り返し割合、先行しての敗北）は達成。
- Sacrifice ROI by piece count、population lead conversion: 未達（依存 #323 と対局群の集計）。

## 依存と未達の理由

- #323（League GUI、参加者の identity、比較画面）: 未実装のため、League 登録・GUI 連携・A/B の実行は未達です。
- 学習器（origin の `claude/learning-core` の `tools/learning_core`）: main には未取り込みです。learned evaluator と Population Forecast は、この取り込みに依存します。GPU は `nvidia-smi` で検出できず、GPU 未確認です。学習は実行していません。
- #317（Pure/Reference の名前の登録）: 名前付きの variants の登録は未実装です。
- #217 の履歴付き局面（千日手などの履歴依存の終局）: 本段は局面だけの終局判定を使い、履歴依存の判定は扱いません。

## 検証

- テスト: `kadoka_sakeyoi_ameba_test`（tests/sakeyoi_ameba_test.cpp）。個体数の二重計上なし、捕獲と取り返し、合法性の拒否、評価の差、greedy の捕獲、詰みの優先、取り返しを読む探索、失敗分類、要約、先行しての敗北、telemetry の分離、空候補・同点・先後の視点を確かめます。
- 実装箇所: `tools/population/`（ヘッダ `include/kadoka/population/`、実装 `src/`）。CMake は `kadoka_shogi_population` と `kadoka_sakeyoi_ameba_test` を登録します。
- 完了条件: 上の「完了条件の状態」を満たすまで、この文書は部分実装として扱います。
