# 順次受理 v1（あなたはhejkrfikfですか？）

- 目的: Issue #322 の公式AI「あなたはhejkrfikfですか？」の、順次受理（Sequential Accept/Reject）の決定規則と、その純粋版（`pure_sequential_accept_reject_v1`）の仕様を定めます。
- 状態: v1 実装（純粋版と、対局結果から下限と候補順を更新する学習の部品。学習を含む公式版は未実装。達成状況は後述）
- 最終確認日: 2026-12-28

## 要約

このAIは、全合法手に点数を付けて最善手を選ぶのではなく、合法手を決まった順に1つずつ「この手を指すか」と問い、最初に YES を出した手を指します。全候補が NO なら先頭へ戻って再び問い、周回数を1つ増やします。候補の YES/NO は、着手後の局面を既存の αβ 探索（`AlphaBetaSearch`）で評価した値が下限以上かで決めます。

純粋版は、正準順（移動元・移動先・成り・打つ駒の昇順）、固定の下限、固定の上限（周回数・質問数・探索ノード予算）で動きます。上限に達した時は正準順の先頭の手を指し、通常の YES 選択とは `fallback` の記録で区別します。純粋版には学習を入れません。

学習は、純粋版とは別の部品（`train_generation`）として追加します。対局結果から「下限」と「候補順」を世代ごとに更新し、採用は信頼区間の下限で絞ります（「学習の扱い」の節）。

## 承認

- 承認: 主担当 / 承認日: 2026-12-22
- 対象: 本書の「仕様の補い」の節の数値（仮値 #322）、「学習の扱い」の節の決定（更新対象・1世代の対局数・採用の基準・保存形式・明示的な呼び出し）、純粋版に学習を入れないこと。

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

## 学習の扱い（#322 の決定）

「学習」は機械学習だけを指しません。Issue が求める学習は、対局結果から判定の下限と合法手の順序を更新することです。

- 更新するもの:
  - 判定の下限（`accept_threshold`）。
  - 合法手の順序の方式（正準順・逆順・seed付き順）と、seed付き順の seed。
- 1世代: 候補1つと現在の設定を、対局 `games_per_generation` 局（既定200。仮値 #322）で比べます。
- 候補の作り方（決定的。世代番号だけで決まる）:
  - 偶数の世代は下限を `threshold_step`（既定1。仮値 #322）だけ上下させます。上下は世代ごとに交互に入れ替えます。下限は ±`threshold_limit`（既定500。仮値 #322）の範囲に収めます。
  - 奇数の世代は順序の方式を、正準順・逆順・seed付き順の順に一つ進めます。seed付き順の seed は世代番号にします。
  - 候補が現在の設定と同じになる時は対局せず、採用しません（理由 `no_change`）。世代番号は進めます。
- 対局結果の数え方:
  - 詰み・投了は、候補の勝ちを1、負けを0とします。
  - 千日手・手数上限は引き分けとして0.5とします。
  - 違法手と例外は結果に数えず、件数を `invalid_games` に別に記録します。
- 採用の基準（gate）:
  - 有効な対局の得点（勝ち1・引き分け0.5・負け0）の平均と、その 95% 信頼区間の下限（正規近似、`z` = 1.96。仮値 #322）を求めます。
  - 下限が 0.5 を超えた時だけ候補を採用します。それ以外は現在の設定を保ちます。
  - 有効な対局が2局未満なら採用しません（理由 `too_few_games`）。
- 保存:
  - 世代番号・下限・順序・seed を、版番号付きのテキスト（先頭行 `kadoka_sequential_accept_checkpoint`、`version 1`）にします。
  - 先頭行が違う、版が違う、項目が欠ける、余分な行がある時は読み込みを拒否します（`invalid_argument`）。読めない版は使いません。
- 呼び出しと安全:
  - 学習は `train_generation` を明示的に呼んだ時だけ動きます。自動の更新はありません。
  - 判定（`select`）は渡された設定で動き、学習の途中で設定を変えません。採用された次の設定は、呼び出し側が次の判定から使います。
  - 学習が使う初期設定は純粋版の既定値（`pure_options`）です。純粋版そのものは学習しません。
- 退けた案:
  - 都度の自動更新（1局ごと・1手ごとに下限や順序を書き換える）: 少ない対局の偶然で設定が揺れ、判定の基準が毎回変わるため、同じ条件の比較ができません。
  - 勝率の点推定だけで採用: 数局の偶然の差で候補が採用されるため。信頼区間の下限で採用を絞ります。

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
| game-result learning             | 実装（`train_generation`。対局結果の得点と信頼区間の下限で採用）       | `test_gate_adopts_clear_win` ほか                                             |
| counterfactual learning          | 未実装                                             | なし                                                                          |
| learned threshold                | 実装（世代ごとに下限を ±step。範囲は仮値 #322）                   | `test_gate_adopts_clear_win`、`test_gate_keeps_current_on_even_split`        |
| learned ordering                 | 実装（順序の方式と seed を世代ごとに進める）                       | `test_too_few_games_and_no_change_are_not_adopted`                          |
| time-aware mode                  | 部分（探索予算で決定的に止まる。実時間は使わない）                       | `test_question_cap_and_budget_fallback`                                     |
| order sensitivity benchmark      | 部分（3つの順で比べる `compare_orders` まで。集計と Pool 連携は無い） | `test_order_sensitivity_records_each_order`                                 |
| question telemetry               | 実装（候補・周・YES/NO・得点・探索ノード・拒否数）                    | `test_trace_json_has_fallback_flag`                                         |
| AI Pool / League登録               | 未実装                                             | なし                                                                          |
| pure_sequential_accept_reject_v1 | 実装（名前と既定設定）                                     | 既定設定を全試験で使用                                                                 |
| 賢者メリースライムExpert I/F              | 未実装                                             | なし                                                                          |
| 逐次受理の再利用境界（NOT_MINUS_V1 の #322 項目） | 実装（再利用する口を決定。外部評価関数で試験）                   | `test_reuse_with_external_evaluator_and_custom_options`                      |

## 再利用境界（#322 の決定）

汎用の逐次受理を他のAI（#505 の not-minus など）から使う時の境界を定めます。案は3つ比べました。

| 案 | 内容 | 判定 |
| --- | --- | --- |
| A: 丸ごと共有 | 選択器・学習・公式の設定・保存先をまとめて共有する | 退けた。公式版の名前と既定値が他AIへ入り、純粋版の条件（学習なし・正準順）が崩れるため |
| B: 判定の口だけ共有 | 評価関数の口・設定・記録・順序の規則・採用の規則を共有し、公式の既定値と保存先は共有しない | 採用。評価関数を差し替えるだけで同じ決定規則（最初のYESで止まる、全NOで先頭へ戻る、上限で正準順の先頭へ fallback）を使え、比較実験の記録形式もそろうため |
| C: 複製 | 他AIが規則を写して実装する | 退けた。fallback の定義や記録の形式が少しずつ食い違い、比較ができなくなるため |

案Bの境界は次のとおりです。

| 部品 | 再利用するか | 理由 |
| --- | --- | --- |
| `alpha_beta::Evaluator`（評価の口） | する | 評価関数の差し替えだけで別のAIが使えるため |
| `SequentialAcceptOptions`、`StopReason`、`QuestionRecord`、`trace_to_json` | する | 呼び出し側が全項目を決め、記録の形式を揃えて比較できるため |
| `canonical_order`、`order_moves` | する | 候補順の規則を1つに保つため |
| `SequentialAcceptSelector::select`、`compare_orders` | する | 決定規則の本体のため |
| `score_of`、`train_generation`（対局は `MatchFn` で呼び出し側が実行） | する | 採用の規則を揃え、対局の実行は持ち込まないため |
| チェックポイントの保存形式 | しない（各AIが自分の版と保存先を持つ） | 学習の状態を AI ごとに分けるため |
| `pure_options`、`kPureName` | しない | 純粋版の既定値。他のAIは自分の設定を作るため |
| 公式版の manifest、AI Pool / League 登録、Expert I/F | しない | 公式版の責務で、#16・#217・Participant Registry に依存するため |

#505（not-minus）の閾値証明探索は、この部品を使うかどうかを #505 で決めます。本書が定めるのは、使う場合に口として何を渡せるかだけです。

試験 `test_reuse_with_external_evaluator_and_custom_options` は、既定値を使わず、外部の評価関数と呼び出し側の設定だけで、全NOの周回上限の fallback（正準順の先頭）と候補順（逆順）が保たれることを確かめます。

## 未達の理由

- 反事実学習（counterfactual）、ContinueValue による停止の学習、NN による候補評価は未実装です。対局結果からの下限と候補順の更新（学習の扱いの節）で、Issue の学習の入口までを実装しました。
- 公式版の manifest、AI Pool / League 登録、賢者メリースライム Expert I/F は、既存の登録の口（Participant Registry 等）の仕様確認が必要なため後続です。

## テスト

`tests/sequential_accept_test.cpp` で、正準順の決定性、逆順と seed 付き順、最初の YES での停止、全 NO での先頭への復帰、周回・質問数・探索予算の上限、2周目の下限の緩和、順序への感度、不正な設定の拒否、記録の JSON、外部の評価関数と呼び出し側の設定での再利用を確かめます。学習については、信頼区間の下限による採用と不採用、引き分けの扱い、違法手と例外の除外、変化の無い候補の非対局、チェックポイントの読み書きと版違いの拒否を確かめます。
