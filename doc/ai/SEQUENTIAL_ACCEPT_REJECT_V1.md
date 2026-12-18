# 逐次 Accept / Reject 選択器 v1（あなたはhejkrfikfですか？）

- 状態: 実装途中（部分実装）
- 最終確認日: 2026-12-18
- Issue: #322（親 #205、関連 #302 #317、#217 #16 #428 #498 #500）

## 目的

合法手を決定論的な順序に並べ、候補を1つずつ「この手を指すか」と問い、最初の YES で止めて指す選択器です。全候補が NO なら先頭へ戻り、周回数（lap）を増やします。全候補の最終 score を並べて argmax する経路は持ちません。周回・質問数・期限の上限は fallback で止め、fallback の手は通常の YES と telemetry 上で区別します。実装は `tools/hejkrfik/hejkrfik.py`（標準ライブラリのみ）で、学習器、League 登録、メリースライム接続は依存先が未実装のため未達です。

## 中核制約

最終着手は次の手順だけで決めます。

1. 正準順序などで並べた合法手を先頭から1つずつ見る
2. 現在の候補に YES / NO を出す（`accept_value >= threshold`）
3. 最初の YES で停止し、その手を指す

禁止: 全候補の score の argmax、全候補を見終えてからの直接選択、top-1 を YES 扱いするだけの偽装。`select_move` は候補ごとに1回だけ判定器を呼び、YES で即 return します（テスト `test_no_argmax_when_first_is_yes` で確認）。

## 処理の流れ

| 段階 | 内容 |
| --- | --- |
| 順序 | `order_moves` が method（canonical / reverse / shuffled / adversarial）で並べる |
| 質問 | `QuestionContext` を作り、`AcceptModel.accept_value` と閾値を比べる |
| 停止 | YES なら `first_yes` で停止 |
| 全NO | 先頭へ戻り lap を +1。拒否履歴は `rejection_summary` で要約 |
| 上限 | lap > `max_laps`、質問数 >= `max_questions`、経過 >= `deadline_ms` で fallback |
| fallback | `canonical_first` は正準順序の先頭、`highest_seen_accept` は質問済みの最大 P(YES)。`is_fallback=True`、YES として数えない |

## 既定値（仮の値）

設計で決まらない値はすべて仮の値で、同じ行に #322 を書いています。実測後に定義します。

- `max_laps=3`、`max_questions=200`、`deadline_ms=5000`、固定閾値 `0.5`、周回ごとの緩和幅 `0.05`、期限による緩和比 `0.5`（`tools/hejkrfik/hejkrfik.py` の定数）

## Issue 項目と実装箇所の対応

| # | Issue の項目 | 実装箇所 | 状態 |
| --- | --- | --- | --- |
| 1 | 公式AI manifest | `build_manifest`、`validate_manifest` | 実装・テスト済み（公式版は表示名のみ。League 登録は依存: #317） |
| 2 | stable canonical order | `Move.key`、`canonical_order` | 実装・テスト済み |
| 3 | Sequential YES/NO selector | `AcceptModel`、`select_move` | 実装・テスト済み |
| 4 | first YES immediate stop | `select_move`（YES で return） | 実装・テスト済み |
| 5 | all-NO -> first candidate loop | `select_move` の lap 処理 | 実装・テスト済み |
| 6 | lap-aware model | `QuestionContext.lap`、`relaxed_threshold` | 枠と既定の緩和式を実装。学習は依存: #322（learning-core） |
| 7 | infinite-loop safety | `SelectorConfig`（max_laps、max_questions、deadline_ms）、`fallback` | 実装・テスト済み |
| 8 | rejection history | `rejection_summary`、`QuestionContext.rejected_count` | 要約は実装。系列モデルは依存: #322 |
| 9 | accept/continue value | `SelectorConfig.continue_value`、閾値関数 | 比較の枠を実装。継続価値の学習は依存: #322 |
| 10 | game-result learning | 未実装 | 依存: #322（learning-core の学習器と対局結果の取り込み） |
| 11 | counterfactual learning | 未実装 | 依存: #322（教師再評価。#16、涙のハートゴーレム側の情報） |
| 12 | learned threshold | `SelectorConfig.threshold`（差し替え口） | 口のみ。学習は依存: #322 |
| 13 | learned ordering | `order_moves` の method 枠 | 口のみ。学習は依存: #322 |
| 14 | time-aware mode | `deadline_ms`、`elapsed_ratio`、`relaxed_threshold` | 期限と経過割合を実装。時間別の方針の実測は依存: #322 |
| 15 | order sensitivity benchmark | `order_sensitivity` | 実装・テスト済み（学習済み判定器での評価は依存: #322） |
| 16 | question telemetry | `QuestionRecord`、`Decision.questions`、`telemetry_summary` | 実装・テスト済み |
| 17 | AI Pool / League登録 | `build_manifest` の participant_id | 登録処理は未実装。依存: #317、#205 の Registry |
| 18 | pure_sequential_accept_reject_v1 | `build_manifest(official=False)` | 実装・テスト済み（機械名のみ） |
| 19 | 賢者メリースライム Expert I/F | `expert_response` | 形式のみ実装。接続は依存: #16 |
| 20 | historical checkpoints | 未実装 | 依存: #322（checkpoint 基盤。#217 の履歴付き局面と併せて） |

本文の完了条件 21 件のうち、実装と検査が済んだのは 1、2、3、4、5、7、15、16、18 の 9 件です。6、8、9、12、13、14、19 は枠だけの部分実装で、10、11、17、20 は未実装です（#322 の依存先）。

## 順序

- `canonical`: move-from、move-to、成りの有無、駒打ちの駒の順で並べる（盤上の移動が駒打ちより前）
- `reverse`: canonical の逆
- `shuffled`: seed 付きの決定論的シャッフル
- `adversarial`: 呼び出し側が与える順位関数の昇順（順位関数は必須）

## テスト

`tests/hejkrfik_test.py`（unittest、14 件）で、正準順序の決定性、最初の YES での即停止、argmax 経路の不在、全NO の周回、上限と fallback の区別、期限、fallback の最大値、seed 付き順序、adversarial の必須性、設定の検証、合法手なし、telemetry、順序感度、manifest、Expert 応答形式を確かめます。

```
python3 tests/hejkrfik_test.py
```

## 未達・依存

- 学習（game-result、counterfactual、learned threshold、learned ordering、継続価値）は learning-core（origin の claude/learning-core、`tools/learning_core`）の接続が必要です。GPU は未確認です。
- League 登録は #317 の Pure AI 契約と #205 の Registry に依存します。
- メリースライム接続は #16 に依存します。
- 学習済み判定器での順序感度と、時間別の閾値の実測値は未取得です。
