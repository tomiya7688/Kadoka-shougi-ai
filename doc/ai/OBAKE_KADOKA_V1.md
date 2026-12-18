# おばけ かどか v1 設計

- 目的: 不完全な認識で刺し、Core の拒否から同じ手番で刺し直す Player の設計と接続点を示します。
- 状態: v1 実装（Python 部分。C++ Runtime の判定器は未接続）
- 最終確認日: 2026-12-18
- 対象 Issue: #216（関連: #84 #87 #203 #6 #8 #13 #14 #16 #217 #428）

## 要約

かどかは、合法手の一覧を見ずに盤面を素朴に見て「この駒を、ここ」と候補を作り、Core の拒否を受けて同じ手番で刺し直す、わざと不完全な Player です。Core の合法性判定は Runtime が行い、かどかは拒否の結果を受け取るだけです。

一局の中だけ拒否と成功から粗い見立てを覚える（`EpisodeMemory`）と、無駄な推論（`Distraction`、みかん等）を seed から再現できる形で入れます。台詞・画像は判断から分離し、ON/OFF で着手を変えません。

## 配置

| 場所                                          | 役割                                                                                        |
| ------------------------------------------- | ----------------------------------------------------------------------------------------- |
| `tools/obake_kadoka/kadoka_core.py`         | 候補生成（盤・持ち駒・成り・打ち）、採点、`EpisodeMemory`、`Distraction`、`KadokaPlayer`、telemetry 分離、provenance |
| `tools/obake_kadoka/kadoka_sfen.py`         | SFEN を自分の向きの盤・持ち駒・手番に変え、候補を USI の手に戻す                                                     |
| `tools/obake_kadoka/kadoka_league.py`       | Core 判定器の接続点、同一手番の刺し直し（`play_turn`）、対局（`play_game`）、baseline（`run_baseline`）、games.jsonl  |
| `tools/obake_kadoka/kadoka_presentation.py` | 台詞・思考の文字列への変換（判断には使わない）                                                                   |
| `tools/obake_kadoka/kadoka_benchmark.py`    | 超軽量ベンチマーク                                                                                 |
| `tests/obake_kadoka/obake_kadoka_test.py`   | 単体テスト（33 件）                                                                               |

Core / Runtime に `if (kadoka)` の分岐は追加しません。

## 候補生成（盤だけを見る）

- 観測は SFEN（`PlayerObservation`）。`parse_sfen` が盤・持ち駒・手番を読む。
- 後手番の盤は 180 度回し、かどかの自分（`self`）が常に 1 段目へ進む向きで見る。
- 移動は駒ごとの粗い表。遮蔽物は見ない（越えて候補を作る）。
- 成り: 成れる駒（歩・香・桂・銀・角・飛）が敵陣（1〜3 段目）へ入る移動に、成らない候補と成る候補（キーに `+`）を両方出す。成った駒は、小駒は金と同じ動き、馬は斜め＋縦横一歩、龍は縦横＋斜め一歩。
- 打ち: 持ち駒ごとに、空きマスへの打ちを候補にする（キーは `P*5e` の形）。二歩・打ち歩詰め・行き所の無い駒は見ない（#216 の許容する誤認）。
- 候補の一意な記号は `key`。拒否済みの判定は `key` で行う。

## 採点と reason code

- 雑音（`NOISE_WEIGHT`）、中央寄りの小さな好み、取れる（`can_capture`）、沢山動く（`many_places`）、`EpisodeMemory` の加減点を足す。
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
- 拒否された候補は同じ手番で再提出しない。提出回数の上限は `retry_limit`（既定 3）。上限に達したら `retry_limit` で止まる。
- Core 判定器の既定値は `UnconnectedCore`。判定を求めると `KadokaError` を出す（未接続を隠さない）。

## baseline と league

- 相手は `RandomOpponent`（Core の合法手から一様乱数）と `MaruStandIn`（#203 の実装が無いための仮の相手。合法手の先頭を選ぶ決定的な手）。
- `run_baseline` は相手ごとに先後を入れ替えて `games` 局指し、勝ち・負け・引き分け、拒否の回数を数える。
- 勝ち越しの閾値は実測後に決める（#216）。Random / Maru の基準値の実測は、Core 判定器の接続後に行う。
- 対局記録は `write_games_jsonl` で usi_match と同じ行の形（moves・result・reason・plies）にする。Dataset Registry の登録は `tools/league_dataset/export_games.py` を使い、`--generator-id obake_kadoka --generator-version <KADOKA_VERSION>` で provenance を残す。

## 分離

- legal な棋譜（`split_telemetry` の `legal`）と拒否の記録（`rejected`）を分ける。拒否は legal の棋譜へ入れない。
- 台詞（`selected_here` の「ここ」、勝ちの「かった うれしい」、負けの「まけた」）は presentation だけが使う。

## 未接続・未実施（#216）

- C++ Runtime（`headless_match`）の判定器との接続は未実装。`UnconnectedCore` が接続点で、ここに Core の判定を入れる。
- Random / Maru の勝ち越し測定と、League balance benchmark は、接続後に行う。現時点の測定値は無い。
- GUI（#87）の表示・再操作は未接続。
- EpisodeMemory の探索反映のうち、千日手・連続王手の判定は #217 の契約に依存する。

## 数値の仮値

| 名前                                | 既定値       | 扱い        |
| --------------------------------- | --------- | --------- |
| `NOISE_WEIGHT`                    | 0.3       | 仮の値（#216） |
| `PREFERENCE_WEIGHT`               | 0.01      | 仮の値（#216） |
| `CAPTURE_BONUS`                   | 1.0       | 仮の値（#216） |
| `MANY_PLACES_THRESHOLD`           | 5         | 仮の値（#216） |
| `MEMORY_BONUS` / `MEMORY_PENALTY` | 0.5 / 1.0 | 仮の値（#216） |
| `EXPLORE_RATE`                    | 0.1       | 仮の値（#216） |
| `EXPLORATION_BUDGET`              | 12        | 仮の値（#216） |
| `DISTRACTION_RATE`                | 0.1       | 仮の値（#216） |

数値は実測後に決めます。棋力目標（Random に明確に勝ち越す、Maru に僅かに勝ち越す）は、Core 判定器の接続後の測定で確かめます。
