# Replay Series Orchestrator（指し直しの対局列）

- 目的: 千日手・持将棋の指し直しを、先後の入れ替えと参加者の対応づけで繰り返す層の仕様を示します。
- 状態: 現行（Issue #83）
- 最終確認日: 2026-12-25
- 関連文書: [ヘッドレス対局 Runtime](HEADLESS_MATCH_RUNTIME.ja.md)、[対局時計と時間切れ負け](MATCH_CLOCK.md)、[持将棋と入玉宣言の裁定](IMPASSE_ADJUDICATION.md)、[千日手の裁定](REPETITION_ADJUDICATION.md)、[対局結果契約](GAME_OUTCOME.md)

## 要約

Replay Series Orchestrator は、1盤の対局を行う Headless Match Runtime の上に置く層です。千日手・持将棋の結果 `GameResult::ReplayRequired` を受け取ると、標準初期局面から新しい盤を始め、Player A と Player B の先後を入れ替えます。盤の裁定（合法手・勝敗・持将棋の判定）は再実装せず、下の層に任せます。

対応するコードは次のとおりです。

- 公開API: `runtime/include/kadoka/runtime/replay_series.hpp`（`run_replay_series`）
- 実装: `runtime/src/replay_series.cpp`
- 試験: `tests/replay_series_test.cpp`（CMake の `replay_series_test`）

## 範囲と対象外

範囲に含むもの:

- 指し直しの繰り返し制御と、盤ごとの先後の入れ替え
- 参加者（Player A / Player B）と手番の色の対応づけ
- 指し直し盤での持ち時間の扱い（`ReplayClockPolicy`）
- 指し直し回数の上限（`max_replays`）と、その停止状態
- 盤ごとの対局記録（`ReplayBoardRecord`）による出自の記録

範囲に含まないもの:

- 合法手の生成、王手・詰み・千日手・持将棋の裁定（[Headless Match Runtime](HEADLESS_MATCH_RUNTIME.ja.md) と各裁定の仕様）
- 対局時計の計算（[Match Clock](MATCH_CLOCK.md)）
- 連盟の集計、Rating、データセットへの保存

## 層の関係

```text
Player A / Player B
        ↓
Replay Series Orchestrator   ← この文書。指し直しの制御・色の入れ替え・参加者の対応づけ
        ↓
Headless Match Runtime       ← 1盤の裁定。GameOutcome と MatchResult を返す
        ↓
Turn Runner / Match Clock    ← 1手の実行と時計の計算
        ↓
Authoritative Core           ← 合法手と局面の正本
```

Series 層が持つのは次の4つだけです。

| 責務 | 内容 |
| --- | --- |
| 指し直しのループ制御 | `ReplayRequired` で次の盤へ進むか、止まるかを決める |
| 色の入れ替え | 盤ごとに先手・後手を入れ替える |
| 参加者の対応づけ | 探索条件と時計を、色ではなく参加者に従わせる |
| 時計の方針と記録 | 指し直し盤の持ち時間を決め、盤ごとの記録を残す |

## 参加者と色

`SeriesParticipant` は `PlayerA` と `PlayerB` の2つです。手番の色（`Color`）とは独立しています。

| 盤 (`board_index`) | 先手 (`black_participant`) | 後手 (`white_participant`) |
| --- | --- | --- |
| 0（最初の盤） | PlayerA | PlayerB |
| 1 | PlayerB | PlayerA |
| 2 | PlayerA | PlayerB |

盤 `k` は、`k` が偶数なら Player A が先手、奇数なら Player B が先手です。

探索条件（`SearchLimits`）と時計（`PlayerTimeControl`）は参加者ごとに設定します。盤を作るときに、その盤で各色を持つ参加者の設定を `MatchLimits` の `black_*` / `white_*` に入れます。

## 指し直しの流れ

1. 盤 0 を、呼び出し元の初期局面から始める。Player A を先手に置く。
2. 盤の結果を `GameResult` で分岐する。

| 盤の結果 (`GameResult`) | Series の状態 (`ReplaySeriesStatus`) | 勝者 |
| --- | --- | --- |
| `BlackWin` / `WhiteWin` | `Decided` | 勝った色の参加者 |
| `Draw` | `Draw` | なし（真の引き分け。指し直しはしない） |
| `Unresolved` | `UnresolvedBoard` | なし（盤が未確定。勝者を作らない） |
| `ReplayRequired`、上限に達している | `ReplayLimit` | なし |
| `ReplayRequired`、上限に達していない | 次の盤へ進む | 未定 |

3. 次の盤は必ず `Position::startpos()` から始める。先後を入れ替える。
4. 時計の方針に従って、参加者の持ち時間を決める（次節）。
5. 1に戻る。

### 例

```text
盤 0: A = 先手, B = 後手  -> ReplayRequired（持将棋）
盤 1: B = 先手, A = 後手  -> WhiteWin（先手 B が投了）
Series の勝者 = A（後手の色を持っていた参加者）
```

## 上限（max_replays）と停止

`max_replays` は、最初の盤を除いた指し直し盤の上限です。

- `max_replays = 0` の場合、盤 0 が `ReplayRequired` なら指し直しを始めず `ReplayLimit` で止まります。
- `max_replays = n` の場合、指し直し盤は最大 `n` 回です。`n` 回目の指し直しの結果も `ReplayRequired` なら `ReplayLimit` で止まります。

`ReplayLimit` で止まったとき、最後の盤の結果は `ReplayRequired` のままです。勝者と敗者は作りません。

## 時計の方針（ReplayClockPolicy）

JSA ルールは、指し直し盤の時計の細則を各イベントの規定に委ねています。Runtime は一つの解釈を固定せず、方針を明示して選びます。

| 方針 | 動作 |
| --- | --- |
| `ResetConfigured` | 各参加者の設定された持ち時間と秒読みに戻す |
| `CarryRemainingMain` | 残りの持ち時間を参加者に従って次の盤へ引き継ぐ。秒読みは参加者の設定値のまま |

`CarryRemainingMain` では、前の盤の `MatchResult.clock` の残り持ち時間を、同じ参加者の `main_time` に入れます。その参加者が先手だった盤の `black_main_remaining`、後手だった盤の `white_main_remaining` を使います。時計の無い参加者は変更しません。

秒読み（`byoyomi`）は、どちらの方針でも参加者の設定値のままです。

## 仮の値（#83）

Issue #83 の本文に値が無いため、次の既定値は仮の値です。

| 項目 | 仮の値 | 場所 |
| --- | --- | --- |
| `clock_policy` の既定値 | `ResetConfigured` | 仮の値（#83） |
| `max_replays` の既定値 | `10` | 仮の値（#83） |

イベントの規定が決まったら、呼び出し側で明示的に指定します。既定値は変えてもこの文書の仕様（方針の意味）は変わりません。

## 記録（provenance）

`ReplaySeriesResult.boards` は、実行した盤を順に並べた記録です。各要素（`ReplayBoardRecord`）は次を持ちます。

- `board_index`: 盤の番号（0 が最初の盤）
- `black_participant` / `white_participant`: その盤で各色を持った参加者
- `match`: Headless Match Runtime の `MatchResult`（結果・理由・着手・最終局面・時計）

`ReplayRequired` の盤も含めて残すため、データセットや連盟の集計で、どの盤が指し直しだったかを後から辿れます。

## 不変条件

- 勝者と敗者は、`status` が `Decided` のときだけ値を持つ。
- 指し直し盤は、`Position::startpos()` から始まる。
- 1盤の裁定は `run_headless_match` の結果をそのまま使う。Series 層は勝敗を変えない。
- 探索条件と時計は参加者に従い、色には従わない。

## 検証

`tests/replay_series_test.cpp` で次を確認します。

- 持将棋の指し直しの後、Player B が先手で投了し Player A が勝つ（盤の色の入れ替えと勝者の対応づけ）
- 千日手の指し直しが2回続いた後、3盤目で決着する（指し直しの繰り返しと、先後の入れ替え）
- 指し直し盤が `Position::startpos()` から始まる
- `max_replays` が 0 と 1 の場合に `ReplayLimit` で止まり、勝者を作らない
- 手数上限による未確定の盤は `UnresolvedBoard` で止まる
- 探索条件が参加者に従う（色が入れ替わっても同じ `node_limit` を使う）
- `CarryRemainingMain` では残り持ち時間を次の盤へ引き継ぎ、`ResetConfigured` では設定値に戻す
- `CarryRemainingMain` では秒読みを設定値のまま保つ（盤 1 の A の最初の `time_limit` が、引き継いだ残り時間と設定の秒読みの和になる）

未検証の項目:

- 真の引き分け（`Draw`）の経路は試験していません。現在のコアルールは `Draw` を出力しないため（[対局結果契約](GAME_OUTCOME.md) の `Draw` の節）、試験する盤を作れません。未実装（依存: 採点される引き分けの方針。Issue 番号は本文に無く未特定）。Series 層の `Draw` 分岐は実装済みです。
- 秒読み（`byoyomi`）が盤をまたいで保たれることは、試験で確認しています（`CarryRemainingMain` の盤 1 で、A の最初の `time_limit` が引き継いだ残り時間と設定の秒読みの和になる）。
