# トレンド-マシン v1

- 目的: Issue #415 のトレンド-マシン（対戦相手が同一局面で最後に指した手を模倣する Persistent Recency AI）の、実装済みの範囲と未着の依存を定めます。
- 状態: v1 部分実装（DB・選択・Engine・Registry 個体・GAME_COMMIT 保留所・同一局面履歴・研究指標は実装済み。対局ハーネス・GUI・減衰は未着）
- 最終確認日: 2026-12-25

## 要約

トレンド-マシンは、対戦相手が実際に指した局面と着手を append-only ログへ追記し、局面ごとの最新観測を索引として保つ永続 DB を持ちます。現在の局面が完全一致で最新観測を持つなら、その手が現局面で合法な場合に限って指します。未観測の局面、または最新手が不合法な局面では、seed 付きの一様ランダムで合法手を選びます。学習器は使わず、勝率・評価値・探索深さは選択に使いません。

今回の追加は、同一局面の観測履歴の取得（`TrendMemory::history`）と、履歴・選択結果から研究指標を求める純粋関数です。対局を実行する部分（対局ハーネス）と GUI は、依存先が main に無いため未実装です（後述）。

## 目的と非目標

- 目的: 「対戦経験が増えるにつれ、着手が最近出会った相手たちの最新の手に置き換わること」を、DB と選択の決定論的な仕様として検証できる状態にする。
- 非目標: 強さの向上、最善手の学習、相手の予測・対策、類似局面の検索、勝率による選択の補正。
- 非目標（今回の範囲外）: 対局の実行、Rating、GUI の描画、減衰（TREND_DECAY）の実装。

## 局面と観測

| 項目         | 内容                                                                       | 根拠                                             |
| ---------- | ------------------------------------------------------------------------ | ---------------------------------------------- |
| 局面キー       | 盤面（81 マス）・手番・両先の持ち駒から作る。手数（ply）は含めない                                     | #415 Exact match only、`canonical_position_key` |
| 観測         | 相手が指す前の局面、相手の合法手、`sequence_id`、相手 ID、対局 ID                               | #415 TrendEntry / TrendObservation             |
| 順序         | `sequence_id`（1 から始まる単調増加）。timestamp は使わない                               | #415 Recency                                   |
| 合法性        | `observe` は Core の `generate_legal_moves` に含まれる手だけを受け付ける。AI 側で合法性を再実装しない | #415 Legality                                  |
| 相手の着手だけを書く | 自分の手は DB へ入れない（呼び出し側の責務）                                                 | #415 What gets written                         |

## 索引と履歴

- `TrendMemory` は `log_`（append-only）、`global_latest_`（局面 → 全相手横断の最新）、`opponent_latest_`（（局面, 相手 ID）→ 相手ごとの最新）、`history_index_`（局面 → `log_` の位置の列）を持ちます。
- `history(position)` は `history_index_` から同一局面の全観測を `sequence_id` 昇順で返します（#415 TrendHistory）。全相手を横断し、相手別の絞り込みは呼び出し側で `opponent_id` により行います。
- `replay` は観測列を `sequence_id` で並べ替えてから、追記順と同じ順で索引を作り直します。順序番号が 0 または重複する列は拒否します。
- `snapshot_upto(n)` は `sequence_id <= n` の観測だけで新しい DB を作ります。過去時点の再現で未来の観測を混ぜないためです（#415 Snapshot / replay）。

## 選択

`select_trend_move` は次の順で手を決めます（#415 Exact match only、Legality、Cold start）。

1. 合法手が無い局面は `std::invalid_argument` で拒否する。
2. 完全一致の最新観測があり、その手が合法手に含まれるなら `trend_hit`（`kTrendHitReason`）で指す。
3. 最新観測はあるが合法手に無いなら `random_illegal_latest`（`kRandomIllegalLatestReason`）。
4. 最新観測が無いなら `random_unobserved`（`kRandomUnobservedReason`）。
5. 3・4 は `seed` から作った `std::mt19937_64` で、棄却サンプリングにより一様に選ぶ。

`trend_age_sequence` は `max_sequence_id - 最新の sequence_id` で、TrendAge の診断値です（#415 TrendAgeGames の sequence 版）。時間版（TrendAgeTime）は wall clock を使わないため未実装です（#415 仕様不足: 表示用 timestamp の扱い）。

## 研究指標（純粋関数）

| 関数                          | 指標                   | 定義                                                                | 状態                     |
| --------------------------- | -------------------- | ----------------------------------------------------------------- | ---------------------- |
| `position_trend_statistics` | ObservationCount（局所） | 履歴の件数                                                             | 実装（#415）               |
| 同                           | TrendChangeCount     | 隣り合う観測で最新手が変わった回数。初回は数えない                                         | 実装（#415）               |
| 同                           | UniqueTrendMoves     | 履歴に現れた異なる手の数                                                      | 実装（#415）               |
| 同                           | TrendLifetime        | 末尾から連続して最新と同じ手が続く件数                                               | 暫定（#415。Issue に式の定義なし） |
| 同                           | TrendVolatility      | 変化回数 ÷（件数 - 1）。件数 1 以下は 0                                         | 暫定（#415。Issue に式の定義なし） |
| `summarize_selections`      | ExactTrendHitRate    | `trend_hit` の件数 ÷ 選択件数。件数 0 は 0                                   | 実装（#415）               |
| 同                           | RandomFallbackRate   | `random_unobserved` と `random_illegal_latest` の件数 ÷ 選択件数。件数 0 は 0 | 実装（#415）               |

暫定の式は、Issue 本文に分母や単位の定義が無いため置いたものです。研究で使う前に、仕様として確定させる必要があります（#415 未解決事項）。

## Engine と Registry

- `TrendMachineEngine` は探索せず、`select_trend_move` の結果を `best_move` に入れます。`info` には選択理由を入れます。評価値・ノード数・深さは 0 です。
- Registry 個体（`pure_latest_opponent_move_v1`）は family・kind・layer・model_id と、scope・相手 ID・seed の hash から作ります。`limit` と `orchestrator` は使わないため固定の hash を入れます（#415）。
- 個体 ID に DB のスナップショット ID（max_sequence_id・schema_version・ruleset）は含めていません。schema_version と ruleset の定義が仕様不足のためです（#415 仕様不足）。

## GAME_COMMIT の保留所

`TrendGameCommitBuffer` は対局中の相手の手を対局 ID ごとに保留し、`commit_game` で記録順に `observe` します。保留中は DB に入らないため、同じ対局中の再出現には使われません（#415 TREND_GAME_COMMIT）。確定の順は `commit_game` の呼び出し順で決まります。

## 依存先（main に無いもの）

| 依存先                                               | 状態                | 影響                                                                               |
| ------------------------------------------------- | ----------------- | -------------------------------------------------------------------------------- |
| 対局ハーネス（LIVE_TREND・GAME_COMMIT・PER_OPPONENT の対局実行） | 未着（runner 未着）     | 観測の書き込みと対局の実行は未実装。学習・対局の実行もしない                                                   |
| GUI（Trend Dashboard、#323）                         | 未着                | 未実装                                                                              |
| #217 の履歴を含む局面キー（history-aware position key）       | 仕様不足              | 実装着手仕様 v2 と v3 で扱いが食い違う（v2 は履歴依存、v3 は opponent_id を検索キーにしない）。現状は盤面・手番・持ち駒の完全一致のみ |
| DB スナップショット ID の schema_version・ruleset           | 仕様不足              | Registry 個体 ID に含められない（#415）                                                     |
| TREND_DECAY（減衰）                                   | 未着。#415 の研究用プリセット | 未実装。official v0 は減衰なし                                                            |
| Trend poisoning・oscillation の benchmark           | 未着。対局ハーネスに依存      | 未実装                                                                              |

## 既定値

| 項目                          | 既定値    | 理由                                                    |
| --------------------------- | ------ | ----------------------------------------------------- |
| `TrendMachineConfig::seed`  | 1      | 暫定値（#415）。seed の設計（参加者 identity への含め方）は Issue 本文の未決事項 |
| `TrendMachineConfig::scope` | Global | official v0 は全相手横断の最新（#415 Opponent identity）         |

## 完了条件の達成状況（Issue #415）

- [x] 合法性を保つ最新手の記憶（Legality）: `observe` と `select_trend_move` で照合（テスト: `illegal_observation_is_rejected_without_changes`、`illegal_latest_falls_back_to_random_legal_move`）
- [x] 合法手が無い局面の拒否（テスト: `empty_candidates_are_rejected`）
- [x] Exact match のみの参照（テスト: `exact_match_only_uses_the_same_board`、`position_key_ignores_ply`）
- [x] 同一局面の履歴（TrendHistory）（テスト: `history_lists_same_position_in_sequence_order`）
- [x] 研究指標の純粋関数（テスト: `position_statistics_follow_the_definitions`、`selection_rates_count_hits_and_fallbacks`）
- [x] Snapshot と replay（テスト: `snapshot_hides_future_observations`、`history_follows_snapshot_and_replay`）
- [ ] Opponent identity と TREND_PER_OPPONENT の対局利用（索引は実装済み。対局ハーネス未着）
- [ ] Trend decay（未実装）
- [ ] Pure / Reference と GUI（名前の定数は実装済み。GUI は #323 に依存して未実装）

## 検証

- `kadoka_trend_machine_test`（Debug、`taskset -c 0 nice -n 19`）: 終了コード 0
- 実行しない: 学習、対局、runner（未着のため）

## 関連

- [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md): 個体 ID と設定 hash の規則
- [シーソー v1](SEESAW_V1.md): 同じ Pure/Reference の登録形式の参考
- [Issue 統合記録（#415 を含む）](../ai_catalog/ISSUES_428-357.md): 仕様の要約と完了条件の一覧
