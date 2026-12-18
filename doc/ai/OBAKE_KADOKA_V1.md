# おばけ かどか v1 設計

- 目的: 不完全な認識で刺し、Core の拒否から同じ手番で刺し直す Player の設計と接続点を示します。
- 状態: v1 実装（Python の Player、Core の GameJudge への接続、Runtime 契約の検査、league 測定まで）
- 最終確認日: 2026-12-18
- 対象 Issue: #216（関連: #84 #87 #203 #6 #8 #13 #14 #16 #217 #428）

## 要約

かどかは、合法手の一覧を見ずに盤面を素朴に見て「この駒を、ここ」と候補を作り、Core の拒否を受けて同じ手番で刺し直す、わざと不完全な Player です。Core の合法性判定は Runtime（Core の GameJudge）が行い、かどかは拒否の結果を受け取るだけです。

一局の中だけ拒否と成功から粗い見立てを覚える（`EpisodeMemory`）と、無駄な推論（`Distraction`、みかん等）を seed から再現できる形で入れます。台詞・画像は判断から分離し、ON/OFF で着手を変えません。

## 配置

| 場所                                             | 役割                                                                                        |
| ---------------------------------------------- | ----------------------------------------------------------------------------------------- |
| `tools/obake_kadoka/kadoka_core.py`            | 候補生成（盤・持ち駒・成り・打ち）、採点、`EpisodeMemory`、`Distraction`、`KadokaPlayer`、telemetry 分離、provenance |
| `tools/obake_kadoka/kadoka_sfen.py`            | SFEN を自分の向きの盤・持ち駒・手番に変え、候補を USI の手に戻す                                                     |
| `tools/obake_kadoka/kadoka_league.py`          | Core 判定器の接続点、同一手番の刺し直し（`play_turn`）、対局（`play_game`）、baseline（`run_baseline`）、games.jsonl  |
| `tools/obake_kadoka/kadoka_presentation.py`    | 台詞・思考の文字列への変換（判断には使わない）                                                                   |
| `tools/obake_kadoka/kadoka_benchmark.py`       | 超軽量ベンチマーク                                                                                 |
| `tools/obake_kadoka/core_oracle/main.cpp`      | Core の `GameJudge` を行単位の問い合わせで提供する実行ファイル（`kadoka_core_oracle`）                            |
| `tools/obake_kadoka/kadoka_oracle.py`          | `kadoka_core_oracle` を子プロセスで使う `CoreProcessOracle`（合法手・受理判定・適用・終局判定）                      |
| `tools/obake_kadoka/kadoka_runtime_player.py`  | Runtime の外部プロセス Player 契約（`PersistentProcessAIBackend`）で動く行プロトコルの Player                  |
| `tools/obake_kadoka/kadoka_maru_adapter.py`    | まる（#203）を league の相手として指させる接続部品                                                           |
| `tools/obake_kadoka/kadoka_league_cli.py`      | League balance benchmark の実行・書き出し（summary・棋譜・拒否の記録・Dataset Registry の形）                   |
| `tests/obake_kadoka/obake_kadoka_test.py`      | 単体テスト（33 件）                                                                               |
| `tests/obake_kadoka/core_integration_test.py`  | Core・Runtime 契約・まるへの接続検査                                                                  |
| `tests/obake_kadoka/runtime_contract_test.cpp` | C++ Runtime の `run_ai_turn` で IllegalMove の同一手番再要求を確かめる                                   |

Core / Runtime に `if (kadoka)` の分岐は追加しません。

## 候補生成（盤だけを見る）

- 観測は SFEN（`PlayerObservation`）。`parse_sfen` が盤・持ち駒・手番を読む。
- 後手番の盤は 180 度回し、かどかの自分（`self`）が常に 1 段目へ進む向きで見る。
- 移動は駒ごとの粗い表。飛び駒は 1 方向ごとに、`blocker_awareness`（既定 0.85）の確率で途中の駒を見る（自駒の手前で止まり、相手駒を取る所で止まる）。見落とした方向は駒を越えた候補になる（遮蔽物の誤認。#216 の許容する誤認）。見落としは手番の初めに seed から決め、同じ手番の刺し直しの間は変えない。
- 成り: 成れる駒（歩・香・桂・銀・角・飛）が敵陣（1〜3 段目）へ入る移動に、成らない候補と成る候補（キーに `+`）を両方出す。成った駒は、小駒は金と同じ動き、馬は斜め＋縦横一歩、龍は縦横＋斜め一歩。
- 打ち: 持ち駒ごとに、空きマスへの打ちを候補にする（キーは `P*5e` の形）。二歩・打ち歩詰め・行き所の無い駒は見ない（#216 の許容する誤認）。
- 候補の一意な記号は `key`。拒否済みの判定は `key` で行う。
- 検討する候補は、seed から決めた順に並べた先頭から `exploration_budget`（既定 12）個を取る。Distraction が起きた手番は budget が少し減る。

## 採点と reason code

- 雑音（`NOISE_WEIGHT`）に、次の小さな好みを足す。いずれも盤面評価や探索ではなく、駒 1 つの局所的な見え方だけを使う。
  - 中央寄り・前へ出る（`ADVANCE_WEIGHT`）・相手の玉に近づく（`KING_NEAR_WEIGHT`）
  - 取れる（`can_capture`。取れる駒の大きさに比例）、沢山動く（`many_places`）
  - 動いた先から相手の玉に届きそうに見える（`king_reach`。台詞は無い）
  - 動いた先が相手の駒の粗い利きに見える時の小さな減点（`DANGER_WEIGHT`）。打ちは少し選びにくくする（`DROP_PENALTY`）
- `EpisodeMemory` の加減点を足す。
- 選んだ候補には `selected_here`（「....ここ」）を付ける。
- 同点は（マス名の順）で決める。

## EpisodeMemory（一局限定）

- 見立ては「駒の種類と向き（成りを含む）」のキー。成功数・拒否数を数える。
- 拒否（IllegalMove）は減点、成功（accepted）は加点。拒否の減点は `EXPLORE_RATE` の確率で外して再探索する。
- `new_game` と `end_game`・`end_draw` で空に戻す。対局をまたいで持ち越さない。
- `Distraction` の出来事は更新に渡さない。

## Distraction（無駄な推論）

- 発生は `seed | 対局 | 手番 | distraction` から決まる乱数で決める（同じ入力なら同じ発生）。
- 発生時は `mikan_found` 等の reason code を trace に残し、検討 budget を `MAX_BUDGET_IMPACT` まで減らす。
- 表示の ON/OFF は発生に影響しない。

## 同一手番の刺し直し（Core 接続点）

- `play_turn` は `propose` → `judge`（Core）→ 受理なら `report(True)`、拒否なら `report(False)` して次の提案を出す。
- 拒否された候補は同じ手番で再提出しない。提出回数の上限は `retry_limit`（既定 60）。上限に達したら `retry_limit` で止まる。Runtime の `max_engine_attempts_per_turn`（既定 3）は、かどかの提案が多くの拒否を前提にするため、かどかの対局では `retry_limit` と同じ値へ上げる（league の測定は 200）。
- 提出回数の上限に達した対局は、Runtime の `EngineAttemptLimit` と同じ未決着として扱い、勝敗に数えない（理由は `engine_attempt_limit:kadoka` または `:opponent`）。

### Core の判定器（`kadoka_core_oracle`）

- `engine/include/kadoka/judge.hpp` の `GameJudge`（合法手・適用・終局判定・千日手・連続王手・持将棋。[Core 判定部品](../specifications/CORE_JUDGE.md)）を、行単位の問い合わせ（`at` `legal` `judge` `apply` `outcome`）で使う実行ファイル。履歴は C++ 側が持つ。
- Python 側の `CoreProcessOracle`（`kadoka_oracle.py`）が `legal_moves`・`judge`・`next_sfen`・`outcome` を提供する。かどかは Core の合法手一覧を候補生成に使わない（相手の Random の合法手選びにだけ使う）。
- 既定の `UnconnectedCore` は、判定器を渡し忘れた時に黙って進まないための明示的な失敗として残す。

### Runtime の外部プロセス Player 契約

- `kadoka_runtime_player.py` は `PersistentProcessAIBackend` の行プロトコル（`request` / `sfen` / `end` → `result` / `move` / `end`）で動く。
- Runtime は IllegalMove のとき、同じ局面でもう一度 Player を呼ぶ。同じ SFEN の再要求を拒否（`report(False)`）、進んだ局面を直前の提案の受理（`report(True)`）と読む。手数が戻れば新規対局として記憶を空にする。
- 候補が尽きたら `action resign` を返す。相互持将棋の申し出は断る。
- `tests/obake_kadoka/runtime_contract_test.cpp`（ctest 名 `obake_kadoka_runtime_contract_test`）が、C++ の `run_ai_turn` で IllegalMove が実際に起き、局面が変わらず、受理された手だけで対局が進むことを確かめる。

## baseline と league

- 相手は `RandomOpponent`（Core の合法手から一様乱数）と `MaruOpponent`（まる #203 の `decide` に Core の拒否を返す。まるの実装は別ブランチのため `KADOKA_MARU_DIR`（`tools/obake_maru`）で場所を渡す。見つからなければ測らず、代用品を黙って使わない）。`MaruStandIn` は #203 の実装が無い環境のための仮の相手で、既定では測らない。
- `run_baseline` は相手ごと・seed ごとに先後を入れ替えて `games` 局指し、勝ち・負け・引き分け・未決着、先手番・後手番別の成績、拒否・記憶の参照・distraction の回数、決着した対局での勝ち割合と Wilson 下限を記録する。版・設定・seed・手数上限も記録する。
- `kadoka_league_cli.py` は `summary.json`・相手ごとの `games_<相手>.jsonl`（棋譜だけ）・`rejected_<相手>.jsonl`（拒否の記録。棋譜と分離）を書き、`--dataset-id` と `--license` を渡すと `tools/league_dataset/export_games.py` で Dataset Registry の形（provenance に `obake_kadoka` と版）にする。
- 勝ち越しの閾値は実測後に決める（#216）。ここでは数を記録するだけで、合否は決めない。
- 対局記録は `write_games_jsonl` で usi_match と同じ行の形（moves・result・reason・plies）にする。

## 分離

- legal な棋譜（`split_telemetry` の `legal`）と拒否の記録（`rejected`）を分ける。拒否は legal の棋譜へ入れない。
- 台詞（`selected_here` の「ここ」、勝ちの「かった うれしい」、負けの「まけた」）は presentation だけが使う。

## 未接続・未実施（#216）

- GUI（#87）の画面側（拒否の表示・再操作・画像の描画）は未実装。かどか側の接続点は `KadokaPresenter.turn_events` と `result_event` で、GUI が受け取る出来事（`thought`・`illegal_notice`・`speech`・`image`）を返す。
- まる（#203）の実装は別ブランチ（`origin/claude/ai-obake-maru`）にあり、この版の `tools/` には無い。測定では `KADOKA_MARU_DIR` で場所を渡した。#203 がマージされれば `tools/obake_maru` が自動で見つかる。
- 勝ち越しの閾値と数値の既定は実測の暫定で、実測後に見直す（#216）。Gaka など通常 AI との対戦は測っていない。
- 拒否の記録（`rejected_*.jsonl`）と強い AI の再評価（Multi-engine Relabeling #8）の接続は未実装。記録の形（局面・候補・reason・版・seed）までを出す。
- 千日手・連続王手・持将棋は Core の `GameJudge` が判定する。かどか自身は見ない（見えないことが仕様）。

## 測定の記録（League balance benchmark）

測定条件: Core の `GameJudge`、手数上限 512、`retry_limit` 200（まる側の提出上限も同じ 200）、先後を半分ずつ、seed 11・12・13 を各 20 局、版 `KADOKA_VERSION` = 0.2.0。調整に使った seed（1・2）とは別の seed で測った。

| 相手（版）                        | 局数  | 勝ち  | 負け  | 引き分け | 未決着（引き分けに含む） | 先手番の勝-負-分 | 後手番の勝-負-分 | 決着した対局の勝ち割合（Wilson 下限） |
| ---------------------------- | --- | --- | --- | ---- | ------------ | --------- | --------- | ---------------------- |
| 完全ランダム（0.1.0）                | 60  | 47  | 2   | 11   | 0            | 23-1-6    | 24-1-5    | 0.959（0.863）           |
| まる（obake-maru-v1-draft、#203） | 60  | 25  | 8   | 27   | 3            | 15-5-10   | 10-3-17   | 0.758（0.590）           |

- 拒否（IllegalMove）は、対 Random で 2250 件・かどかの着手 5237 回、対 まる で 10292 件・9928 回。記憶の参照があった提案は 5683 件・17257 件。Distraction の発生は 695 件・2045 件。
- 棋譜・拒否の記録・Dataset Registry の形は `kadoka_league_cli.py` が書く（`summary.json`・`games_*.jsonl`・`rejected_*.jsonl`・`dataset/`）。
- 読み方: Random には勝ちが負けを大きく上回る。まるには勝ち越すが、引き分け（手数上限・未決着）が約半分で、圧倒はしていない。閾値は未確定のため合否は決めない（#216）。

数値の既定の決め方: Random に勝ち越すこと、Maru に僅かに勝ち越して圧倒しないことを目標に、盤面評価を足さず、候補の検討数（`exploration_budget`）、見立ての加点（`MEMORY_BONUS`）、局所的な小さな好み（相手の玉へ近づく・玉に届く・取られそうな先を避ける）だけを調整した。

## 数値の仮値

| 名前                                    | 既定値               | 扱い        |
| ------------------------------------- | ----------------- | --------- |
| `NOISE_WEIGHT`                        | 0.3               | 仮の値（#216） |
| `PREFERENCE_WEIGHT`                   | 0.01              | 仮の値（#216） |
| `CAPTURE_BONUS`                       | 1.0（取れる駒の大きさに掛ける） | 仮の値（#216） |
| `MANY_PLACES_THRESHOLD`               | 5                 | 仮の値（#216） |
| `ADVANCE_WEIGHT` / `KING_NEAR_WEIGHT` | 0.05 / 0.15       | 仮の値（#216） |
| `KING_REACH_BONUS` / `DANGER_WEIGHT`  | 0.8 / 0.5         | 仮の値（#216） |
| `DROP_PENALTY`                        | 0.3               | 仮の値（#216） |
| `BLOCKER_AWARENESS`                   | 0.85              | 仮の値（#216） |
| `MEMORY_BONUS` / `MEMORY_PENALTY`     | 0.1 / 1.0         | 仮の値（#216） |
| `EXPLORE_RATE`                        | 0.1               | 仮の値（#216） |
| `EXPLORATION_BUDGET`                  | 60                | 仮の値（#216） |
| `RETRY_LIMIT`                         | 200               | 仮の値（#216） |
| `DISTRACTION_RATE`                    | 0.1               | 仮の値（#216） |

数値は実測後に見直します。
