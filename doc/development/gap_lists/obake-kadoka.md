# 欠落リスト: obake-kadoka

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18

- AI 本体: 実装済み（v1）。`engines/obake_kadoka/`、テスト `tests/obake_kadoka_test.cpp`・`tests/obake_kadoka_league_test.cpp`、設計書 [OBAKE_KADOKA_V1](../../ai/OBAKE_KADOKA_V1.md)

- 読み方: 「未実装」は実装が見つからなかったもの。「一部」は実装の一部と残件を分けたもの。「未了」は依存する Issue・共通部分の完了待ち。

- 状態: 未承認（承認欄は空。未了・一部の項目を確認してから、主担当が日付を書く）

- 対象: Issue #216（本文の完了条件 25 項目に統合）。子 Issue は無し。関連 Issue は #84 #87 #203 #6 #8 #13 #14 #16 #217 #428 #305。

- 確認元: 本ブランチ（2026-12-18）。Issue 本文は REST の `gh api` で取得。

## 1. 完了条件の表

| 項目 | Issue | 設計書 | 実装 | 状態 |
| --- | --- | --- | --- | --- |
| 1. 不完全候補生成 | #216 | `ai/OBAKE_KADOKA_V1.md` | `kadoka_perception.cpp`、`kadoka_candidate_generator.cpp` | 実施 |
| 2. Brain / Thought Trace | #216 | 同上 | `kadoka_brain.cpp`、`kadoka_thought_trace.cpp` | 実施 |
| 3. reason code（「....ここ」「取れる」「これ沢山動く」） | #216 | 同上 | `kadoka_reason.hpp`、`kadoka_presenter.cpp` | 実施 |
| 4. IllegalMove → 同一手番 retry（既存 Runtime 契約） | #216, #84 | 同上 | `kadoka_engine.cpp`（同一局面の再呼び出しで拒否を判定。Runtime は変更なし） | 実施 |
| 5. GUI で「ここ」/勝敗発言/画像表示を接続 | #216, #87 | 同上 | 接続点 `KadokaPresenter::frame_for_turn`（`kadoka_presenter.cpp`）。描画は ui/ の担当 | 一部（依存: #87） |
| 6. presentation 無効時は演出なしで再計算 | #216 | 同上 | `KadokaPresenter::speech` が無効時に空。提案列は表示設定に依らない（テスト済み） | 実施 |
| 7. headless league に参加 | #216, #84 | 同上 | `make_kadoka_participant`、`make_random_baseline_participant`（`kadoka_league_link.cpp`）。`obake_kadoka_league_test` で schedule と headless 対局を実行 | 一部（実プールへの登録は依存: #305） |
| 8. legal game data と rejected telemetry を分離 | #216, #6 | 同上 | `kadoka_telemetry.cpp`（JSONL 2 種、schema 分離）。テストで混ざらないことを確認 | 一部（正式 TrainingRecord は依存: #6） |
| 9. Dataset Registry の provenance へ接続 | #216, #13, #14 | 同上 | `make_kadoka_dataset_metadata`（`kadoka_league_link.cpp`）。`DatasetRegistry::add` と重複拒否をテスト | 一部（学習データとしての統合は依存: #13 #14） |
| 10. 一局限定の KadokaEpisodeMemory | #216 | 同上 | `kadoka_episode_memory.cpp` | 実施 |
| 11. accepted / IllegalMove から粗いルール推定を更新 | #216 | 同上 | `KadokaEpisodeMemory::key_of`、`record_accepted`、`record_rejected` | 実施 |
| 12. EpisodeMemory を次の手番の探索へ反映 | #216, #217 | 同上 | `KadokaBrain::choose` の記憶の点。履歴付き探索（#217）は未使用 | 実施（千日手判定は #217 の対象外） |
| 13. 終局・新規対局で EpisodeMemory を完全リセット | #216, #217 | 同上 | 仕様: 初期局面の出現（最初の呼び出しを含む）で `start_game` が記憶・乱数・拒否記録を空にする。Engine に終局通知は追加しない（設計書の仕様）。テスト済み | 実施 |
| 14. EpisodeMemory の更新を Thought Trace へ記録 | #216 | 同上 | `KadokaThoughtTrace::memory_update` ほか | 実施 |
| 15. fixed seed reproducibility | #216 | 同上 | `kadoka_random.hpp`（決定的）。テスト済み | 実施 |
| 16. KadokaDistraction（みかん等の reason code） | #216 | 同上 | `kadoka_distraction.cpp` | 実施 |
| 17. Distraction が探索 budget へ軽微に影響 | #216 | 同上 | `candidate_cut`、`exploration_cost`（`kadoka_brain.cpp`） | 実施 |
| 18. EpisodeMemory と Distraction を分離 | #216 | 同上 | `KadokaDistraction::roll` は記憶を引数に取らない。テストで記憶件数 0 を確認 | 実施 |
| 19. Distraction を seed/config で再現 | #216 | 同上 | テスト「同じ seed」「無駄な推論」 | 実施 |
| 20. lightweight benchmark | #216 | 同上 | `tests/obake_kadoka_bench.cpp`。Release 約 28〜37 us / 手（最終版 3 回）、Debug 約 385 us / 手。規則の知覚を足して修正前（3.8〜11.7）より遅い。軽量性の目標値は未定 | 実施 |
| 21. Random baseline へ明確に勝ち越す | #216 | 同上 | `tests/obake_kadoka_vs_random.cpp`。v2 で既定を変えた後、既定設定で 200 局中 196 勝 0 敗（決着局の勝率 1.00、95%下限 0.981）。旧既定は 143 勝 1 敗（下限 0.962）。設計書の「測定」節 | 実施（達成を保つ）
| 22. Maru baseline へ僅かに勝ち越す | #216, #203, #519 | 同上 | `tests/obake_kadoka_vs_maru.cpp`。まる 3c8ee5c、held-out（seed_base=600000、未使用の seed）200 局で 106 勝 31 敗、決着の勝率 0.774（95% 下限 0.697）。選んだ設定は mobility 0、material 30、king_guard 30（事前登録の v2）。設計書の「Maru との比較」節 | 達成（判定は下限 0.5 超えだけ）。「僅か」の定義は未確定のため #519 で再確認。違法手 12.3% は設計どおり（候補生成は変えない）
| 23. 通常 AI へ勝つための高性能評価関数を追加しない | #216 | — | 評価関数・探索・完全合法手生成は持たない | 充足 |
| 24. League balance benchmark（先後・複数 seed・version/config 記録） | #216, #428, #305 | 同上 | 指標の計算と記録: `kadoka_balance.cpp`（`compute_balance_report`）、テスト `obake_kadoka_balance_test`。複数 seed 基点の実行は `obake_kadoka_vs_maru ... seed_banks=600000,700000`（基点ごとに局を実行して `compute_balance_report` で集計）。実行例: 2 基点 × 100 局で 140 局決着、決着の勝率 0.843（95% 下限 0.774）、先手 0.829・後手 0.857、基点の seed は 200 個すべて異なる。注: seed 600000 は前段の判定 seed と同じで、この実行は動作確認と記録の用途（判定に使わない）。実際のプール（League の対戦相手の集合）での実行は未実施 | 一部（依存: #428（実プール）、#305（登録））
| 25. tests / docs | #216 | 同上 | `tests/obake_kadoka_test.cpp`、`tests/obake_kadoka_league_test.cpp`（ctest）、設計書、本リスト | 実施 |

## 2. 設計にあるが未実装（Issue 番号つき）

- GUI の描画と IllegalMove の演出: #87（台詞文字列・画像の可否・frame_for_turn は実装済み）。
- Maru 側の基準（比較相手）: #203（`engines/obake_maru/` 無し）。
- 実際のプールへの登録: #305。League 学習・対局数の測定（24）: #428。
- 履歴付きの探索契約（千日手・連続王手）: #217（Kadoka は履歴を使わない）。
- TrainingRecord schema（legal game data と rejected telemetry の正式保存）: #6。
- Dataset Registry の学習データとしての統合: #13 #14。

## 3. 本文の矛盾・未確定（Issue 番号つき）

01. **教師データの扱い（#216, #6, #14）**: Kadoka の受理手を学習教師に入れるかは未確定。実装は受理手を `rejected_log` と分けて保持するだけで、教師化はしない。
02. **棋力目標の強さ（#216）**: 既定設定の Kadoka は Random に 143 勝 1 敗（21 の測定）。既定値は変えていない（見落とし 500・0 より良い）。
03. **retry の上限（#216, #84）**: 再試行回数は Runtime の `max_engine_attempts_per_turn`（既定 3）に従う。候補が尽きた時は Kadoka が投了を返す（設計の選択。`kadoka_engine.cpp`）。試行上限で止まった局は勝敗に数えず「停止」として別に数える（設計書の測定節の記録形式）。
04. **拒否情報の受け渡し（#216, #84, #87）**: `Engine` の API に拒否の通知が無いため、同一局面の再呼び出しで判定する。Runtime の変更は行わない（設計書に記載）。
05. **Distraction と再現性（#216）**: `distraction_enabled` と予算への影響は設定値で切り替える。presentation とは独立（テスト済み）。
06. **命名の重複（#216）**: `KadokaEpisodeMemory` と `tools/specialty/.../episode_state.hpp` は別物として併存させる。
07. **#428 との衝突（#216, #428）**: Kadoka は永続学習の対象にしない（設計どおり）。#428 の対象に含めるかは未確定。
08. **依存の順序（#216, #217）**: 記憶の候補順位への反映は #217 無しで実装した。履歴付き探索は未使用。
09. **「ユーザー確定仕様ではない」節（#216）**: 評価指標候補（Maru への「僅かに」等）は未確定のため、21・22・24 は未了のまま残す。
10. **「最弱級」と「Maru ≲ Kadoka」（#216, #203）**: まる（#203、3c8ee5c）は本ブランチへ取り込んで比較した。held-out（seed_base=100000）で 200 局中 39 勝 59 敗、決着の勝率 0.398（95% 下限 0.307）。まるの王手中の違法手は 8 件まで減った。まるの試行上限の停止は 36 局（設計書の「Maru との比較」）。
11. **21 の原因（#216）**: 修正前は試行上限停止が主因だった。原因は王手を見ないこと（ablation で確認）、規則にない候補（行き所・二歩）、遮蔽の見落としで拒否が続くこと。見直しで解消。打ち歩詰め・連続王手は未対応（残件）。

## 4. 共通部分への依存（D-63）

- 依存: リーグ対局の時間切れの修正（AI_BUILD_QUEUE の共通部分。PR #494 でマージ済み（6bc0580）。キュー表の状態は「作業中」のまま）。
  - 「時間切れ済み」とは扱わない。対局の時計を伴う League 実対局（21・24）は、この修正の完了待ち。
  - 時間切れ `doc/specifications/MATCH_CLOCK.md` と `runtime/src/match_clock.cpp` は既存だが、共通部分として未完了のため依存に残す。
- 依存: 駒損と玉の安全度のコマンド（#495。closed。ce2282b で main に入り、`tools/position_metrics` と仕様 POSITION_METRICS_V1.md がある。キュー表の状態は「未着手」のまま）。
  - Kadoka は評価関数を持たないため、v1 の提案には不要。Maru 側（#203）や評価を使う比較で必要になれば、その時に依存として使う。

## 5. 残件

- Release 計測は最終版で 3 回（約 28〜37 us / 手）。修正前は約 4〜12 us / 手。環境差の確認は未実施。
- 打ち歩詰めは対応済み（王手の歩打ちだけ Core の合法手判定で見て減点。テストあり）。千日手・連続王手の裁定は Core が行う（Kadoka は規則を作らない）。連続王手を避ける動きは履歴付き探索（#217）の依存。
- 24（#428・#305）は依存のまま。22 は未達（held-out の下限 0.307）。事前登録の手順（tuning 400000、held-out 500000）で選んだ mobility_weight=1 も held-out で下限 0.420。再調整は #519。League 上の実対局の時間切れは共通部分（PR #494）に依存する。

## 承認

- 承認日: （未承認）
