# 順次受理 v1（あなたはhejkrfikfですか？）

- 目的: Issue #322 の公式AI「あなたはhejkrfikfですか？」の、順次受理（Sequential Accept/Reject）の決定規則と、その純粋版（`pure_sequential_accept_reject_v1`）の仕様を定めます。
- 状態: v1 実装（純粋版のみ。学習を含む公式版は未実装。達成状況は後述）
- 最終確認日: 2026-12-22

## 要約

このAIは、全合法手に点数を付けて最善手を選ぶのではなく、合法手を決まった順に1つずつ「この手を指すか」と問い、最初に YES を出した手を指します。全候補が NO なら先頭へ戻って再び問い、周回数を1つ増やします。候補の YES/NO は、着手後の局面を既存の αβ 探索（`AlphaBetaSearch`）で評価した値が下限以上かで決めます。

純粋版は、正準順（移動元・移動先・成り・打つ駒の昇順）、固定の下限、固定の上限（周回数・質問数・探索ノード予算）で動きます。上限に達した時は正準順の先頭の手を指し、通常の YES 選択とは `fallback` の記録で区別します。学習は入れていません（後述の未達）。

## 承認

- 承認: 主担当 / 承認日: 2026-12-22
- 対象: 本書の「仕様の補い」の節の数値（仮値 #322）と、純粋版に学習を入れないこと。

## 対象読者と使い方

`SequentialAcceptSelector` に `alpha_beta::Evaluator` と `SequentialAcceptOptions` を渡します。

- `select`: 局面の1手と質問の記録（`SequentialAcceptResult`）を得ます。
- `compare_orders`: 正準順・逆順・seed付き順で同じ局面を選び、候補順への感度（order sensitivity）を得ます。
- `trace_to_json`: 質問の記録を可視化用の JSON 文字列にします。
- `pure_options`: 純粋版の既定設定を得ます。

## 決定規則

1. 合法手を候補順に並べます（既定は正準順）。
1. 質問ごとに、上限（質問数・探索予算）に達していないかを確かめます。達していれば fallback で止まります。
1. 候補を評価します。相手に合法手が無ければ詰みとして確定し、探索で深さ1以上が得られたら根の視点の評価値を使います。深さ1も得られなければ評価は無く、NO として扱います。
1. 評価値が、その周の下限以上なら YES とし、その手を指して止まります。後続の候補は評価しません。
1. NO なら次の候補へ進みます。最後の候補の次は先頭へ戻り、周回数を1つ増やします。周回数が `max_laps` を超えたら fallback で止まります。

決定規則に全候補の評価を並べて最大を選ぶ経路はありません。質問の記録は、最後の質問だけが YES で、その前は全て NO になります（試験で確かめます）。

## 仕様の補い（Issue に数値が無いため）

Issue は、上限の具体値と下限の具体値を書いていません。次の値を仮値とし、設定として外から変えられるようにします。仮値は学習や実測から自動で変えません。

| 項目                 | 既定値      | 理由                                             |
| ------------------ | -------- | ---------------------------------------------- |
| `child_depth`      | 2        | 既存のノットマイナスの既定と同じにそろえた（#322）                    |
| `node_limit`       | 1000000  | 候補1つあたりの探索ノード数。既存の既定にそろえた（#322）                |
| `accept_threshold` | 0        | 根の視点で0以上なら YES。Issue の「十分に指してよい」を最も単純に表す（#322） |
| `lap_relaxation`   | 0        | 2周目以降の下限の緩和量。0で全周同じ（純粋版は固定）（#322）              |
| `max_laps`         | 3        | 全NOが続いた時の周回の上限（#322）                           |
| `max_questions`    | 100000   | 質問の総数の上限（#322）                                 |
| `node_budget`      | 10000000 | 局面全体の探索ノード予算。決定的な期限として使う（#322）                 |

fallback は正準順の先頭の手です。fallback は通常の YES と `fallback` と `reason` で区別して記録し、棋力の評価に YES として数えません。

## 完了条件の達成状況

| 完了条件（Issue #322）                 | 状態                                              | テスト                                                                         |
| -------------------------------- | ----------------------------------------------- | --------------------------------------------------------------------------- |
| 公式AI manifest                    | 未実装（公式版は学習を含むため後続）                              | なし                                                                          |
| stable canonical order           | 実装                                              | `test_canonical_order_is_deterministic`                                     |
| Sequential YES/NO selector       | 実装                                              | `test_first_yes_stops_immediately` ほか                                       |
| first YES immediate stop         | 実装                                              | `test_first_yes_stops_immediately`、`test_real_evaluator_stops_at_first_yes` |
| all-NO -> first candidate loop   | 実装                                              | `test_all_no_wraps_to_first_candidate_and_caps`                             |
| lap-aware model                  | 部分（周回数を記録し、下限を周ごとに緩和できる。学習はしない）                 | `test_lap_relaxation_accepts_in_second_lap`                                 |
| infinite-loop safety             | 実装（周回・質問数・探索予算の3上限と fallback）                   | `test_question_cap_and_budget_fallback`                                     |
| rejection history                | 部分（拒否数を記録。判断には使わない）                             | なし                                                                          |
| accept/continue value            | 未実装（下限による判定のみ。ContinueValue は無い）                | なし                                                                          |
| game-result learning             | 未実装（対局結果を使う学習は無い）                               | なし                                                                          |
| counterfactual learning          | 未実装                                             | なし                                                                          |
| learned threshold                | 未実装                                             | なし                                                                          |
| learned ordering                 | 未実装                                             | なし                                                                          |
| time-aware mode                  | 部分（探索予算で決定的に止まる。実時間は使わない）                       | `test_question_cap_and_budget_fallback`                                     |
| order sensitivity benchmark      | 部分（3つの順で比べる `compare_orders` まで。集計と Pool 連携は無い） | `test_order_sensitivity_records_each_order`                                 |
| question telemetry               | 実装（候補・周・YES/NO・得点・探索ノード・拒否数）                    | `test_trace_json_has_fallback_flag`                                         |
| AI Pool / League登録               | 未実装                                             | なし                                                                          |
| pure_sequential_accept_reject_v1 | 実装（名前と既定設定）                                     | 既定設定を全試験で使用                                                                 |
| 賢者メリースライムExpert I/F              | 未実装                                             | なし                                                                          |

## 未達の理由

学習に関わる項目（game-result learning、counterfactual、learned threshold、learned ordering、accept/continue value の学習）は、Issue の意図が対局結果からの調整を求めるため、本来は後続の公式版で扱います。本書の v1 では、対局結果の集計方法と、学習の更新先（下限と候補順）の扱いを決める設計が未決定のため、実装していません。数値を変える仕組みは、純粋版には入れていません。

Pool 登録、Expert I/F、manifest は、既存の登録の口（Participant Registry 等）の仕様確認が必要なため後続です。

## テスト

`tests/sequential_accept_test.cpp` で、正準順の決定性、逆順と seed 付き順、最初の YES での停止、全 NO での先頭への復帰、周回・質問数・探索予算の上限、2周目の下限の緩和、順序への感度、不正な設定の拒否、記録の JSON を確かめます。
