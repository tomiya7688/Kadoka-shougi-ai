# 逐次受理 AI「あなたはhejkrfikfですか？」v1（#322）

- 目的: 全候補へ点数を付けて最大を選ぶのではなく、合法手を正準順に並べ、「この手を指しますか？」へ YES/NO で答え、最初の YES で指す公式 AI の純粋基準を定めます。
- 状態: 実装済み（純粋規則・Core adapter・Registry・リーグ対局・テスト付き。学習と外部連携は未実装）
- 最終確認日: 2026-12-25

## 要約

- Registry ID は `pure_sequential_accept_reject_v1`。Core の合法手・終端・千日手だけを使う。
- 合法手を移動元・移動先・成り・駒打ちの順の正準順に並べ、候補を 1 つずつ受理判定器へ渡す。閾値以上なら YES で即座に止まり、その手を指す。
- 全候補が NO なら先頭へ戻り、周回を増やして閾値を下げる。周回と質問数には硬い上限があり、超えた場合と時間切れ・中断の場合は、正準順の先頭の合法手（fallback）を指す。fallback は YES として数えない。
- 受理判定器は、指した後の局面の終端・千日手を Core で調べ、相手の全合法手に対する駒割りの最悪値で評価する（2 手先までの駒割り）。
- 学習（閾値・順序・Continue Value・反事実）、賢者メリースライム Expert、GUI は未実装（欠落リストを参照）。

## 対象ファイル

- 純粋規則（Core 非依存）: `tools/pure_sequential_accept/include/kadoka/sequential_accept/sequential_accept.hpp` と `tools/pure_sequential_accept/src/sequential_accept.cpp`（名前空間 `kadoka::shogi::sequential_accept`）。`make_order`・`threshold_for_lap`・`run_sequential_accept` を持つ。
- Core adapter: `tools/pure_sequential_accept/include/kadoka/sequential_accept/sequential_engine.hpp` と `tools/pure_sequential_accept/src/sequential_engine.cpp`。`decide_sequential_move`、`measure_order_sensitivity`、`SequentialAcceptEngine`（`Engine` 派生、`name()` は `pure_sequential_accept_reject_v1`）。
- Registry とリーグ: `tools/pure_sequential_accept/include/kadoka/sequential_accept/sequential_league.hpp` と `tools/pure_sequential_accept/src/sequential_league.cpp`。`make_sequential_participant`、`register_sequential_participant`、`run_sequential_league`。種別は `classical`、層は `raw`（学習を持たないため）。
- CMake: `kadoka_shogi_pure_sequential_accept`、`kadoka_shogi_pure_sequential_accept_league`、テスト `pure_sequential_accept_test`（`tests/pure_sequential_accept_test.cpp`）。

## 決定規則

```
order = make_order(候補数, 順序, seed)           // Canonical / Reverse / Seeded
lap = 1
loop:
  if lap > max_laps: 停止（LapCap）
  for p in order:
    停止要求（中断・時間切れ）または質問数 >= max_questions なら停止
    score = judge(p, 拒否履歴)
    if score >= threshold(lap): YES。p を指して停止（Accepted）
    拒否履歴へ記録（NO）
  lap += 1                                       // 全 NO なら先頭へ戻る
```

- `threshold(lap) = base_threshold_cp - (lap - 1) * lap_relax_cp`。
- YES が無い停止では、正準順の先頭（canonical first legal）を指す。info の `fallback=1` で判別する。
- `node_limit` は質問数の上限として、`max_questions` と小さい方を使う。`time_limit` は質問の前に経過を確かめる。`depth_limit` は使わない。

## 受理判定器（v1）

- 候補 m を指した後の局面 after について、評価値を根の手番から見て返す。
  - after が終端なら、勝ちは +100000、負けは -100000、引分は 0（Core の `adjudicate_terminal_position`）。
  - 履歴があれば、末尾に after を足して Core の `adjudicate_repetition` を調べる。通常の千日手は 0、連続王手の千日手は反則側の負け。
  - 相手の全合法手について駒割りを調べ、最も悪い値から、指す前の駒割りを引いた値を返す。駒割りは 1 点 100 の歩から、飛車 1000、角 800 などの暫定値（#322）。
- 仮の値（評価値の大きさ、周回の緩め幅、上限）はすべて #322 の暫定値として、コードの同じ行に印を付けている。

## 完了条件の達成状況

| 完了条件 | 状態 | 内容 |
| --- | --- | --- |
| 公式AI manifest | 一部 | Registry の個体（`make_sequential_participant`）と config hash で代替。`kadoka.best_manifest.v1` の JSON 出力は未実装 |
| stable canonical order | 達成 | 移動元（駒打ちは後）、移動先、成り、駒種の順の安定ソート |
| Sequential YES/NO selector | 達成 | `run_sequential_accept` |
| first YES immediate stop | 達成 | 最初の YES で停止する（テストで確認） |
| all-NO -> first candidate loop | 達成 | 全 NO で先頭へ戻り、周回を増やす |
| lap-aware model | 一部 | 周回で閾値を緩める（固定の規則）。周回ごとに学習する判定器は未実装 |
| infinite-loop safety | 達成 | `max_laps`、`max_questions`、時間切れ、中断。いずれも合法 fallback |
| rejection history | 達成（要約） | NO の件数と最大評価値を判定器へ渡す。系列モデルは未実装 |
| accept/continue value | 未達 | Continue Value は学習に依存するため未実装 |
| game-result learning | 未達 | 対局結果から学ぶ仕組みは未実装（学習基盤と #16 等に依存） |
| counterfactual learning | 未達 | 反事実の推定は学習基盤に依存するため未実装 |
| learned threshold | 未達 | 閾値は固定（`base_threshold_cp`、`lap_relax_cp`） |
| learned ordering | 未達 | 順序は Canonical・Reverse・Seeded（seed 固定）のみ |
| time-aware mode | 一部 | 時間切れで停止し fallback。時間に応じて質問数を変える規則は未実装 |
| order sensitivity benchmark | 一部 | `measure_order_sensitivity` が食い違いの割合を返す。標準評価器との比較は未実施 |
| question telemetry | 達成 | `SequentialTrace`（停止理由、周回、質問数、拒否履歴、質問ごとの記録）と info 文字列 |
| AI Pool / League 登録 | 達成 | `register_sequential_participant`、`run_sequential_league`（固定条件の対局で合法性を確認） |
| pure_sequential_accept_reject_v1 | 達成 | Registry ID と `SequentialAcceptEngine::name()` |
| 賢者メリースライム Expert I/F | 未達 | #16 に依存するため未実装 |

## 退けた案と理由

- 全候補の評価値を並べて argmax する方式: 本 AI の制約に反するため採らない。判定器は候補を 1 つずつ評価し、argmax は使わない。
- 通常 Policy の top-1 を YES 扱いする方式: 制約の偽装になるため採らない。
- 閾値を手で値ごとに分ける方式: 周回で緩める一本の規則にして、同じ規則の範囲で試せるようにした。
- fallback を「YES」として数える方式: 棋力の水増しになるため採らない。`fallback=1` で区別する。
- 駒割りの 1 手読みだけの判定器: 相手の取り返しを見ないため、2 手先（相手の全応手）まで読む方式を採った。より深い読みは探索の追加として後続に回す。
- 既存の `ノットマイナス v1`（`tools/not_minus`）へ統合する案: 評価値 0 以上で即採用する別の仕様のため、統合せず別の Registry ID にした。

## 欠落リスト（外部依存と学習基盤）

- 学習系（Continue Value、ゲーム結果学習、反事実、学習済み閾値、学習済み順序）は、対局データの保存基盤と学習器に依存するため未実装。
- 賢者メリースライム Expert（#16）と GUI（#323）は外部依存のため未実装。
- 公式 AI manifest の JSON 出力は、`kadoka.best_manifest.v1` の構成要素を決めてから追加する。

## 仕様不足（#322）

依存しない部分は実装済みです。次の項目は、仕様や外部の決定が無いため、値を推測して置かず未実装のままにしています。

- 公式 AI manifest の JSON 出力: `kadoka.best_manifest.v1` は raw 層で model 参照を必須とします。古典 AI は学習 model を持たないため、model の id・version と layer を決める仕様が未定です。依存: 公式 manifest の構成要素の決定。
- time-aware mode の質問数規則: 残り時間の区分と区分ごとの質問数が未定です。依存: 時間区分と上限値の仕様決定。
- order sensitivity benchmark の標準評価器との比較: 比較対象の標準評価器と評価条件が未定です。依存: 評価条件の仕様決定。
- Continue Value、学習済み閾値、学習済み順序、反事実、ゲーム結果学習: 依存: 対局データの保存基盤と学習器。
- 賢者メリースライム Expert I/F: 依存: #16。
- GUI: 依存: #323。

## 関連

- [Pure 参照 AI の設計](../development/PURE_REFERENCE_AI_DESIGN.md)
- [ノットマイナス v1](tree/NOT_MINUS_V1.md)
- [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)
- [Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md)
