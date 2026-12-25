# トレンド-マシン v0

## 要約

- 目的: 相手が同一局面で最後に指した手を、次は自分が指す。観測は相手の着手だけを append-only ログに残し、完全一致の局面について最新の観測を索引で引きます。
- 状態: v0 実装の一部（DB・選択・GAME_COMMIT 保留所・Registry 個体）。対局ハーネス・GUI・減衰・Pure/Reference の対局登録は仕様不足のため未実装です（Issue #415）。
- 最終確認日: 2026-12-25
- 親ページ: [設計書の目次](../README.md)
- 関連機能・ADR: [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[AIリーグ Rating Store v1](LEAGUE_RATING_STORE_V1.md)、Issue #415（元仕様）、Issue #382（アーキテクチャ）

## 背景と範囲

- 解決する問題: 対局で相手が実際に指した局面と着手を蓄積し、同じ局面に再び出会ったときに最新の相手着手を再現する古典AIが必要です。
- 対象: 完全一致局面の最新相手着手の記憶（TREND_LATEST）、相手ごとの最新（TREND_PER_OPPONENT、研究用）、GAME_COMMIT の保留所、Registry 個体 `pure_latest_opponent_move_v1` の登録、snapshot と replay。
- 対象外: 類似局面検索、勝率・評価値による選択、相手モデル化（Trap Mouse #307 の領域）、探索による知識生成（Rinne #406 の領域）、頻度集計（INDEX #346 の領域）。

## 要件

- 利用者が達成すること: 相手の最新の手を、次の自分の手番で再現する。未観測の局面では一様ランダムに指す。
- 機能要件:
  - 相手の着手だけを観測として書き込み、自分の着手は書き込まない（自己模倣ループを避ける）。
  - 局面の完全一致（盤面・手番・持ち駒）だけで引く。手数は含めない。
  - 最新性は DB 内の単調増加する `sequence_id` で決める。timestamp は表示用。
  - 選択基準は最新性だけ。勝率・評価値・探索深さは使わない。
  - 最新手が現局面で不合法なら、その手を使わず一様ランダムに指す（異常として診断する）。
- 品質要件・制約:
  - 合法性の判定は Core の `generate_legal_moves` だけで行い、AI 側で再実装しない。
  - 同じ入力と同じ seed なら同じ手を返す（replay 可能）。
- 前提条件: 対局の相手識別子と対局識別子が、呼び出し側から渡されること。

## 設計

- 構成要素と責務（C++ 名前空間 `kadoka::shogi::trend_machine`）:

| 要素 | 責務 |
| --- | --- |
| `canonical_position_key` | 盤面・手番・持ち駒から正準な PositionKey を作る |
| `TrendMemory` | 観測の append-only ログと、Global・PerOpponent の最新索引を持つ |
| `select_trend_move` | 完全一致の最新手を選ぶ。無ければ seed 付き一様ランダム |
| `TrendGameCommitBuffer` | GAME_COMMIT 用に、対局中の観測を保留し、対局終了時に確定する |
| `TrendMachineEngine` | DB の最新手を指す名前なしの Engine。探索も履歴も使わない |
| `make_trend_machine_participant` | Registry に登録する `pure_latest_opponent_move_v1` の個体を作る |

- データ形式・状態:
  - `TrendObservation`: `position_key`、`move`、`sequence_id`（1 から始まる）、`opponent_id`、`source_game_id`。
  - `TrendMemory` の索引: `global_latest_`（PositionKey から最新観測）、`opponent_latest_`（PositionKey と相手 ID の組から最新観測）。
  - 観測の追記は `observe` だけが行い、`sequence_id` を割り当てる。外部からの観測は `replay` で `sequence_id` の検証を通す。
- 入力・出力・エラー:
  - `observe` は、移動が局面の合法手に無ければ `std::invalid_argument` を投げ、DB を変えない。
  - `replay` は、`sequence_id` が 0 または重複していれば `std::invalid_argument` を投げる。
  - `select_trend_move` は、局面に合法手が無ければ `std::invalid_argument` を投げる。
- 権限・セキュリティ: DB は読み取りと追記だけを行う。外部の観測は合法性の照合を必ず通す。
- 代替案と採用理由:
  - 最新手だけを保存する案は、監査と replay ができないため採用しない。append-only ログを正本にし、索引はログから再構築できるようにする。
  - timestamp で最新を決める案は、replay の決定論を壊すため採用しない。
  - 乱数は `seed` から毎回作り直す。`seed` は参加者 ID に含めて再現可能にする。

## 動作フロー

```mermaid
sequenceDiagram
  participant Opp as 相手の着手（観測源）
  participant Buf as TrendGameCommitBuffer（GAME_COMMIT の保留所）
  participant DB as TrendMemory（append-only ログと最新索引）
  participant Sel as select_trend_move（決定的な選択）
  Opp->>DB: observe（LIVE_TREND の場合、局面と相手の手）
  Opp->>Buf: stage（GAME_COMMIT の場合、対局中は保留）
  Buf->>DB: commit_game（対局終了時に記録順で確定）
  Sel->>DB: latest（現在局面の完全一致を引く）
  Sel-->>Sel: 最新手が合法なら trend_hit、無ければ一様ランダム
```

- 新しい観測の利用タイミング: LIVE_TREND は観測を即時反映する。GAME_COMMIT は対局終了時に反映し、同じ対局中の再出現には使わない。どちらを official にするかは対局ハーネスの仕様で決める（Issue #415）。

## インターフェース

- 呼び出し元 / 呼び出し先: 対局ハーネスが `observe` と `stage`/`commit_game` を呼ぶ。Engine は `select_trend_move` を呼ぶ。Core の `generate_legal_moves` と `kadoka::best::Participant` に依存する。
- API・イベント・永続化: 永続化の形式は未定です。DB のログは `log()` で読み取り専用に取り出せる。
- 互換性: 本体の CMake ターゲットは `kadoka_shogi_trend_machine`、試験は `kadoka_trend_machine_test` です。

## 失敗時・運用

- 失敗パターンと復旧:
  - 最新手が現局面で不合法: `random_illegal_latest` として一様ランダムに指す。DB は変更しない。
  - 未観測の局面: `random_unobserved` として一様ランダムに指す。
  - 対局が破棄された場合の保留: 未定義のため、確定されない保留は残る（Issue #415 の対局ハーネス仕様で決める）。
- ログ・監視: 選択理由（`reason`）と `trend_age_sequence`（最新観測からの sequence 差）を診断値として返す。
- 移行・ロールバック: snapshot は `snapshot_upto(max_sequence_id)` で過去時点の DB を作る。未来の観測は混ぜない。

## 検証

- 正常系: 完全一致の最新手を指す（`trend_hit`）。PerOpponent は相手ごとに最新を引く。GAME_COMMIT は確定まで DB に入らない。
- 異常系: 合法手に無い観測の拒否、`sequence_id` の 0・重複の拒否、合法手の無い局面の拒否。
- 性能・セキュリティ: 小さな合成データで試験する。大規模な対局データは使わない。
- 完了条件（Issue #415 の完了条件に対応）:

| 完了条件 | 状態 | 根拠 |
| --- | --- | --- |
| 合法性を保つ最新手の記憶（Legality） | 済 | `observe` と `select_trend_move` の合法性照合。試験 `kadoka_trend_machine_test` |
| Exact match のみの参照 | 済 | `canonical_position_key` の完全一致だけで引く |
| Opponent identity と TREND_PER_OPPONENT | 部分 | 索引と引く関数は実装。対局ハーネスは未実装 |
| Trend decay | 仕様不足（Issue #415） | 忘れる確率の定義と数値が本文に無い。推測の数値は入れない |
| Snapshot と replay | 部分 | `snapshot_upto` と `replay` は実装。`schema_version` と `ruleset` の定義が仕様不足（Issue #415） |
| Pure / Reference と GUI | 部分 | 個体 `pure_latest_opponent_move_v1` の登録と定数は実装。GUI（Trend Dashboard）は仕様不足（Issue #415） |

## 関連資料

- 実装: `tools/trend_machine/include/kadoka/trend_machine/trend_machine.hpp`、`tools/trend_machine/src/trend_machine.cpp`
- 試験: `tests/trend_machine_test.cpp`（CMake ターゲット `kadoka_trend_machine_test`）
- 元仕様: Issue #415（トレンド-マシン）
- 未解決事項（仕様不足・Issue #415）:
  - TREND_DECAY の忘却の定義（確率・単位・数値）。
  - snapshot の `schema_version` と `ruleset` の定義（個体 ID に含めていない理由は `make_trend_machine_participant` の補足を参照）。
  - GUI（Trend Dashboard）の画面仕様と、#323 との接続。
  - 対局ハーネス（LIVE_TREND・GAME_COMMIT・PER_OPPONENT）の設定の扱いと、保留の破棄の扱い。
  - seed の設計（既定値 1 は暫定値。Issue #415 の seed 設計で決める）。
