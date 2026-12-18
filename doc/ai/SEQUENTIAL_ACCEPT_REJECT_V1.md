# 逐次 Accept / Reject 選択器 v1（あなたはhejkrfikfですか？）

- 状態: 未完了（Issue #322 は open。依存先の #217、#16、#205、#317 が入るまで接続口と合成検証のみ）
- 最終確認日: 2026-12-18
- Issue: #322（親 #205、関連 #302 #317、#217 #16 #428 #498 #500）

## 目的

合法手を決定論的な順序に並べ、候補を1つずつ「この手を指すか」と問い、最初の YES で止めて指す選択器です。全候補が NO なら先頭へ戻り、周回数（lap）を増やします。全候補の最終 score を並べて argmax する経路は持ちません。周回・質問数・期限の上限は fallback で止め、fallback の手は通常の YES と telemetry 上で区別します。選択器は `tools/hejkrfik/hejkrfik.py`（標準ライブラリ）、学習型は `tools/hejkrfik/learned.py`（torch で学習し numpy で推論）、League 登録と Expert I/F は `tools/hejkrfik/league.py` にあります。学習基盤は origin の claude/learning-core を `tools/learning_core/` へ取り込んで使います。

## 中核制約

最終着手は次の手順だけで決めます。

1. 正準順序などで並べた合法手を先頭から1つずつ見る
2. 現在の候補に YES / NO を出す（`accept_value >= threshold` かつ、継続価値がある時は `accept_value >= continue_value`）
3. 最初の YES で停止し、その手を指す

禁止: 全候補の score の argmax、全候補を見終えてからの直接選択、top-1 を YES 扱いするだけの偽装。`select_move` は候補ごとに1回だけ判定器を呼び、YES で即 return します（テスト `test_no_argmax_when_first_is_yes`）。learned 順序は「先に問う順」だけを決め、YES / NO は逐次判定が決めます。

## 処理の流れ

| 段階 | 内容 |
| --- | --- |
| 順序 | `order_moves` が method（canonical / reverse / shuffled / adversarial / learned）で並べる |
| 質問 | `QuestionContext`（拒否履歴 `rejected_values`、残り候補 `remaining_moves` を含む）を作り、判定器と閾値を比べる |
| 継続価値 | `learned_continue_value` が残り候補の P(YES) の平均を返す（次に 1 つ問った時の期待値） |
| 停止 | YES なら `first_yes` で停止 |
| 全NO | 先頭へ戻り lap を +1。拒否履歴は `rejection_summary` で要約し、特徴に入れる |
| 上限 | lap > `max_laps`、質問数 >= `max_questions`、経過 >= `deadline_ms` で fallback |
| fallback | `canonical_first` は正準順序の先頭、`highest_seen_accept` は質問済みの最大 P(YES)。`is_fallback=True`、YES として数えない |

## 学習（learned.py）

- 入力特徴 12 個（`question_features`）: 候補の位置、周回、拒否数、残り数、経過割合、拒否履歴の平均と最大、候補の種類（駒打ち・成り・距離・移動先・移動元）。
- 判定器: 隠れ層 16 の MLP。学習は `learning_core.device.resolve_device` で GPU 優先・無ければ CPU（BCE、Adam）。推論は numpy の重みで行う。
- 2 段階学習: 第 1 段は拒否履歴なしで学習し、その出力を拒否履歴にして第 2 段を学習する（学習と推論の入力を揃えるため）。
- 学習データは 2 周目まで含める（`TRAINED_LAPS`）。周回が効く判断を学ぶため。
- ラベル（`make_label`）: 反事実（教師値が最大から許容差 `REGRET_EPSILON` 以内なら 1）、対局結果（結果 × 教師値 / 最大）、混合（重み `GAME_LABEL_WEIGHT`）。
- 後悔量（`counterfactual_report`）: 選んだ手、最良の代替、後ろに残っていた最良、後悔量（最良の代替との差）。
- 学習順序（`learned_scorer`）: 拒否履歴の無い初期文脈で P(YES) の高い順に問う。
- 閾値（`select_threshold`）: 事前登録した閾値候補 `THRESHOLD_GRID` から、学習側の局面で「教師値 - 質問数 × `QUESTION_COST`」の平均が最大のものを選ぶ。
- 事前登録の分割（`run_benchmark`）: 先頭 `SPLIT_TRAIN_RATIO`（2/3）を学習・閾値選択に使い、残りで評価する。評価は canonical の固定閾値、継続価値つき、learned 順序を比べる。
- 時間対応（`relaxed_threshold`）: 周回と期限の経過割合に応じて閾値を下げる。

## Issue 項目と実装箇所の対応

状態の区分: 「検証済み」は本ブランチ内の実装と検査が通ったもの、「接続口」は依存先が入るまで合成データで検証した枠、「未達」は依存先が無く完了していないものです。Issue #322 の完了条件は 19 件（1〜19）です。20 番目は実装フェーズの項目で完了条件には含まれません。Issue #322 は open のままで、完了扱いの項目はありません。

| # | Issue の項目 | 実装箇所 | 検証 | 状態 |
| --- | --- | --- | --- | --- |
| 1 | 公式AI manifest | `build_manifest`、`validate_manifest`（hejkrfik.py） | `test_manifest_required_fields` | 検証済み（League 登録の契約は依存: #317） |
| 2 | stable canonical order | `Move.key`、`canonical_order` | `test_canonical_order_is_deterministic` | 検証済み |
| 3 | Sequential YES/NO selector | `AcceptModel`、`select_move` | `test_first_yes_stops_immediately` 他 | 検証済み |
| 4 | first YES immediate stop | `select_move`（YES で return） | `test_first_yes_stops_immediately`、`test_no_argmax_when_first_is_yes` | 検証済み |
| 5 | all-NO -> first candidate loop | `select_move` の lap 処理 | `test_all_no_wraps_to_first_and_counts_laps` | 検証済み |
| 6 | lap-aware model | `QuestionContext.lap`、特徴、2 周目の学習データ、`relaxed_threshold`（learned.py） | `test_training_includes_second_lap` | 接続口（実局面の学習は依存: #217） |
| 7 | infinite-loop safety | `SelectorConfig`（max_laps、max_questions、deadline_ms）、fallback | `test_fallback_is_not_counted_as_yes`、`test_deadline_triggers_fallback` | 検証済み |
| 8 | rejection history | `rejected_values`、`rejection_summary`、特徴 5・6、2 段階学習 | `test_features_include_rejection_history` | 接続口（実局面の学習は依存: #217） |
| 9 | accept/continue value | `SelectorConfig.continue_value`、`learned_continue_value` | `test_continue_value_is_mean_of_remaining`、`test_selector_with_learned_parts` | 接続口（実局面の学習は依存: #217） |
| 10 | game-result learning | `make_label` の対局結果モード、`train_accept_model(mode=game_result)` | `test_labels_by_mode` | 接続口（実対局結果は依存: #217） |
| 11 | counterfactual learning | `make_label` の反事実モード、`counterfactual_report` | `test_counterfactual_regret`、`test_labels_by_mode` | 接続口（実局面の教師評価は依存: #217、Expert 再評価は依存: #16） |
| 12 | learned threshold | `select_threshold`、`THRESHOLD_GRID`、`run_benchmark` | `test_threshold_is_from_grid` | 接続口（実局面の閾値選択は依存: #217） |
| 13 | learned ordering | `order_moves(method=learned)`、`learned_scorer` | `test_learned_order_follows_scores` | 接続口（実局面の順序評価は依存: #217） |
| 14 | time-aware mode | `deadline_ms`、`elapsed_ratio`、`relaxed_threshold` | `test_time_relaxed_threshold` | 接続口（実時間の実測は依存: #217） |
| 15 | order sensitivity benchmark | `order_sensitivity`（scorer を渡せる） | `test_telemetry_and_order_sensitivity`、`test_order_sensitivity_covers_adversarial`（4 方式の合成検査。#322） | 接続口（学習済み判定器の実局面評価は依存: #217） |
| 16 | question telemetry | `QuestionRecord`、`Decision.questions`、`telemetry_summary` | `test_telemetry_and_order_sensitivity` | 検証済み |
| 17 | AI Pool / League登録 | `Participant`、`validate_participant`、`registry_document`、`hejkrfik_participants`（league.py） | `test_registry_document_and_validation`、`test_participant_identity` | 未達（登録文書と個体 ID まで。League 対局・Rating 反映は依存: #205、#317） |
| 18 | pure_sequential_accept_reject_v1 | `build_manifest(official=False)`、`hejkrfik_participants` の Pure 個体 | `test_manifest_required_fields` | 検証済み（League 対局は依存: #317） |
| 19 | 賢者メリースライム Expert I/F | `expert_response`（hejkrfik.py）、`validate_expert_reply`、`expert_evidence`、`EvidenceAcceptModel`（league.py） | `test_expert_reply_validation_and_evidence` | 未達（I/F と検証は実装済み。実 Expert との接続は依存: #16） |
| 20 | historical checkpoints（実装フェーズ 20。完了条件外） | `save_historical_checkpoint`（learning_core の checkpoint を使う）、履歴版の Participant | `test_save_historical_checkpoint`、`test_historical_checkpoints_are_participants` | 接続口（保存と個体登録は検証済み。履歴版の対局評価は依存: #205） |

集計（完了条件 19 件）: 検証済み 8 件（1、2、3、4、5、7、16、18）、接続口 9 件（6、8〜15）、未達 2 件（17、19）。完了は 0 件です。実装フェーズ 20 は接続口として別に記録します。

## 既定値（仮の値）

設計で決まらない値は、すべて同じ行に #322 を付けた仮の値です。学習・評価の前に固定し、実測後に見直すときは Issue で記録します。

- 選択器: `max_laps=3`、`max_questions=200`、`deadline_ms=5000`、固定閾値 `0.5`、周回ごとの緩和幅 `0.05`、期限による緩和比 `0.5`
- 学習: 隠れ層 16、エポック 300、学習率 0.01、2 周目まで学習、許容差 0.05、閾値候補 0.3〜0.7、質問コスト 0.005、混合の重み 0.5、分割比 2/3、盤の升数 81
- 証拠の混合: 重み 0.5（#322、#16 接続後に実測）

## テストと検査

- `tests/hejkrfik_test.py`（選択器、15 件）
- `tests/hejkrfik_learned_test.py`（学習・League・Expert、18 件）
- `tests/learning_core/learning_core_test.py`（取り込んだ学習基盤、19 件）

```
python3 tests/hejkrfik_test.py
PYTHONPATH=tools/hejkrfik:tools python3 tests/hejkrfik_learned_test.py
```

## 実行環境

GPU は未確認です（この環境では `nvidia-smi` が無く、`resolve_device` は CPU に落ちて `fallback_reason` を記録する）。学習は CPU（torch 2.16.0+cpu）で検証しました。

## 未了・依存

- 実対局の教師と対局結果: 合成局面（`synthetic_positions`）で検証しています。実局面の教師値（探索・評価）と対局結果の取り込みは依存: #217（探索共通基盤）、#428（学習の取り込み先）。
- 賢者メリースライム Expert との接続: I/F と検証は実装済みです。実 Expert の応答を受ける処理は依存: #16。
- AI Pool / League 登録は登録文書と個体 ID までです。League での対局・Rating への反映は依存: #205（League scheduler）、#317（Pure AI 契約）。
- 合成データで得た数値は実力の証拠ではありません。
