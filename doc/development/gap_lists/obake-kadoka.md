# 欠落リスト: obake-kadoka

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18

- AI 本体: 実装済み（v1）。`engines/obake_kadoka/`、テスト `tests/obake_kadoka_test.cpp`、設計書 [OBAKE_KADOKA_V1](../../ai/OBAKE_KADOKA_V1.md)

- 読み方: 「未実装」は実装が見つからなかったもの。「一部」は実装の一部と残件を分けたもの。「未了」は依存する Issue の完了待ち。

- 状態: 未承認（承認欄は空。未了・一部の項目を確認してから、主担当が日付を書く）

- 対象: Issue #216（本文の完了条件 25 項目に統合）。子 Issue は無し。関連 Issue は #84 #87 #203 #6 #8 #13 #14 #16 #217 #428 #305。

- 確認元: origin/main と本ブランチ（2026-12-18）。Issue 本文は REST の `gh api` で取得。

## 1. 完了条件の表

| 項目 | Issue | 設計書 | 実装 | 状態 |
| --- | --- | --- | --- | --- |
| 1. 不完全候補生成 | #216 | `ai/OBAKE_KADOKA_V1.md` | `kadoka_perception.cpp`、`kadoka_candidate_generator.cpp` | 実施 |
| 2. Brain / Thought Trace | #216 | 同上 | `kadoka_brain.cpp`、`kadoka_thought_trace.cpp` | 実施 |
| 3. reason code（「....ここ」「取れる」「これ沢山動く」） | #216 | 同上 | `kadoka_reason.hpp`、`kadoka_presenter.cpp` | 実施 |
| 4. IllegalMove → 同一手番 retry（既存 Runtime 契約） | #216, #84 | 同上 | `kadoka_engine.cpp`（同一局面の再呼び出しで拒否を判定。Runtime は変更なし） | 実施 |
| 5. GUI で「ここ」/勝敗発言/画像表示を接続 | #216, #87 | 同上 | 文言と可否は `kadoka_presenter.cpp`。描画・拒否の演出は未実装 | 一部（依存: #87） |
| 6. presentation 無効時は演出なしで再計算 | #216 | 同上 | `KadokaPresenter::speech` が空を返す。提案列は表示設定に依らない（テスト済み） | 実施 |
| 7. headless league に参加 | #216, #84 | 同上 | `run_engine_turn` で対局できる（テスト済み）。Participant 登録は未実装 | 一部（依存: #305） |
| 8. legal game data と rejected telemetry を分離 | #216, #6 | 同上 | `KadokaEngine::rejected_log()` を合法手列と分けて保持。sidecar 保存は未実装 | 一部（依存: #6） |
| 9. Dataset Registry の provenance へ接続 | #216, #13, #14 | 同上 | `kadoka_provenance_entries`。Registry への書き込みは未実装 | 一部（依存: #13 #14） |
| 10. 一局限定の KadokaEpisodeMemory | #216 | 同上 | `kadoka_episode_memory.cpp` | 実施 |
| 11. accepted / IllegalMove から粗いルール仮説を更新 | #216 | 同上 | `KadokaEpisodeMemory::key_of`、`record_accepted`、`record_rejected` | 実施 |
| 12. EpisodeMemory を次の手番の探索へ反映 | #216, #217 | 同上 | `KadokaBrain::choose` の記憶の点。履歴付き探索（#217）は未使用 | 実施（千日手判定は #217 の対象外） |
| 13. 終局・新規対局で EpisodeMemory を完全リセット | #216, #217 | 同上 | 初期局面の出現で `start_game` が空にする。Engine に終局通知が無いため、終局直後ではなく次の対局の開始で破棄する | 一部（依存: #217） |
| 14. EpisodeMemory の更新を Thought Trace へ記録 | #216 | 同上 | `KadokaThoughtTrace::memory_update` ほか | 実施 |
| 15. fixed seed reproducibility | #216 | 同上 | `kadoka_random.hpp`（決定的）。テスト済み | 実施 |
| 16. KadokaDistraction（みかん等の reason code） | #216 | 同上 | `kadoka_distraction.cpp` | 実施 |
| 17. Distraction が探索 budget へ軽微に影響 | #216 | 同上 | `candidate_cut`、`exploration_cost`（`kadoka_brain.cpp`） | 実施 |
| 18. EpisodeMemory と Distraction を分離 | #216 | 同上 | `KadokaDistraction::roll` は記憶を引数に取らない。テストで記憶件数 0 を確認 | 実施 |
| 19. Distraction を seed/config で再現 | #216 | 同上 | テスト「同じ seed」「無駄な推論」 | 実施 |
| 20. lightweight benchmark | #216 | 同上 | `tests/obake_kadoka_bench.cpp`（Debug で約 98 us / 手）。Release 値は未計測 | 一部 |
| 21. Random baseline へ明確に勝ち越す | #216, #305, #428 | 同上 | 未実施（League 実対局と Random 側 baseline が無い） | 未了（依存: #305, #428） |
| 22. Maru baseline へ僅かに勝ち越す | #216, #203 | 同上 | 未実施（`engines/obake_maru/` が無い） | 未了（依存: #203） |
| 23. 通常 AI へ勝つための高性能評価関数を追加しない | #216 | — | 評価関数・探索・完全合法手生成は持たない | 充足 |
| 24. League balance benchmark（先後・複数 seed・version/config 記録） | #216, #428, #305 | 同上 | 未実施（provenance の項目は用意済み） | 未了（依存: #428, #305） |
| 25. tests / docs | #216 | 同上 | `tests/obake_kadoka_test.cpp`（ctest）、設計書、本リスト | 実施 |

## 2. 設計にあるが未実装（Issue 番号つき）

- GUI の描画と IllegalMove の演出: #87（台詞文字列と画像の可否は実装済み）。
- Maru 側の基準（比較相手）: #203（`engines/obake_maru/` 無し）。
- League への登録と実対局: #305。League 学習・対局数の測定: #428。
- 履歴付きの探索契約（千日手・連続王手）: #217（Kadoka は履歴を使わない）。
- TrainingRecord schema（legal game data と rejected telemetry の sidecar 保存）: #6。
- Dataset Registry への書き込み: #13 #14。

## 3. 本文の矛盾・未確定（Issue 番号つき）

01. **教師データの扱い（#216, #6, #14）**: Kadoka の受理手を学習教師に入れるかは未確定。実装は受理手を `rejected_log` と分けて保持するだけで、教師化はしない。
02. **棋力目標の強さ（#216）**: 絶対勝率は League の測定後に決める（未了の 21・22・24）。
03. **retry の上限（#216, #84）**: 再試行回数は Runtime の `max_engine_attempts_per_turn`（既定 3）に従う。候補が尽きた時は Kadoka が投了を返す（設計の選択。`kadoka_engine.cpp`）。
04. **拒否情報の受け渡し（#216, #84, #87）**: `Engine` の API に拒否の通知が無いため、同一局面の再呼び出しで判定する。Runtime の変更は行わない（設計書に記載）。
05. **Distraction と再現性（#216）**: `distraction_enabled` と予算への影響は設定値で切り替える。presentation とは独立（テスト済み）。
06. **命名の重複（#216）**: `KadokaEpisodeMemory` と `tools/specialty/.../episode_state.hpp` は別物として併存させる。
07. **#428 との衝突（#216, #428）**: Kadoka は永続学習の対象にしない（設計どおり）。#428 の対象に含めるかは未確定。
08. **依存の順序（#216, #217）**: 記憶の候補順位への反映は #217 無しで実装した。履歴付き探索は未使用。
09. **「ユーザー確定仕様ではない」節（#216）**: 評価指標候補（Maru への「僅かに」等）は未確定のため、21・22・24 は未了のまま残す。
10. **「最弱級」と「Maru ≲ Kadoka」（#216, #203）**: Maru 側が未実装（#203）のため比較できない。

## 4. 確認できなかった点・残件

- 時間切れ（対局時計）: `doc/specifications/MATCH_CLOCK.md` と `runtime/src/match_clock.cpp` で実装済みのため、Kadoka の依存には挙げない。
- 駒損と玉の安全度のコマンド: Kadoka は評価関数を持たないため依存しない。Maru 側（#203）で必要になれば、その時に確認する。
- Release ビルドの計測値（20）と、League 上の勝率（21・22・24）は未実施。

## 承認

- 承認日: （未承認）
