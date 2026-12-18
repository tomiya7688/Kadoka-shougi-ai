# 欠落リスト: obake-kadoka

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18（Core の GameJudge への接続、Runtime 契約の検査、league 測定の後に状態を更新）

- AI 本体: Python の Player（tools/obake_kadoka）と、Core の判定器（kadoka_core_oracle）・Runtime 契約・まるとの接続を実装。GUI 画面側（#87）だけが未実装

- 読み方: 「未実装」は、実装が見つからなかったもの。「未確認」は、設計書や Issue 本文を読めなかったもの（実装の有無ではありません）。

- 状態: 未承認（承認欄は空。未確認の項目を確認してから、主担当が日付を書く）

- 位置づけ: [AI 構築キュー](../AI_BUILD_QUEUE.md) の手順3 の下書き。実装の根拠にはまだしない。

- 対象: Issue #216（本文の完了条件 30 項目）。子 Issue は無し（`sub_issues` が空）。本文の関連 Issue は #84 #87 #203 #6 #8 #13 #14 #16 #217 #428。

- 確認元: `git fetch -q origin` 後の origin/main。Issue は REST の `gh api` で取得（2026-12-18 時点）。

- 略称: 設計書 = `doc/` 配下、実装 = origin/main の `tools/` `engine/` `runtime/` 等。`engines/obake_kadoka/` は origin/main に存在しない。

- 注意: `doc/ai_catalog/ISSUES_251-203.md` の #216 節は 2026-12-17 時点で全項目「未実装」、「設計書: 未作成」。

## 1. 完了条件の表

| 項目                                                         | Issue          | 設計書                                                           | 実装                                                     | 状態                                                                                   |
| ---------------------------------------------------------- | -------------- | ------------------------------------------------------------- | ------------------------------------------------------ | ------------------------------------------------------------------------------------ |
| 1. Kadoka Player の不完全候補生成                                  | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（Python。盤・持ち駒・成り・打ち。test）                                                          |
| 2. Kadoka Brain / Thought Trace                            | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（Python）                                                                           |
| 3. 「....ここ」「取れる」「これ沢山動く」の reason code                      | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成                                                                                   |
| 4. IllegalMove → 同一手番 retry が既存 Runtime 契約上で動く             | #216, #84      | `doc/specifications/PLAYER_JSON_AND_GAME_HISTORY.md`（#84 の契約） | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（C++ の run_ai_turn で IllegalMove 後の同一手番再要求を検査: obake_kadoka_runtime_contract_test） |
| 5. GUI で「ここ」/勝敗発言/画像表示を接続                                  | #216, #87      | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装（#87 の illegal 表示は未実装。ui/ に該当なし）                    | 部分（presenter の turn_events / result_event まで。GUI 画面側は #87 で未実装）                      |
| 6. presentation 無効時は演出なしで再計算                               | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（テストあり）                                                                            |
| 7. headless league に参加                                     | #216, #84      | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（外部プロセス Player kadoka_runtime_player.py と league CLI。測定は 512 手上限で実施）               |
| 8. legal game data と rejected telemetry を分離                | #216, #6       | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（games\_*.jsonl と rejected\_*.jsonl を分離。棋譜へ混入しないことをテスト）                            |
| 9. Dataset Registry の provenance へ接続                       | #216, #13, #14 | `doc/training/DATASET_REGISTRY_V1.md`                         | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（league_dataset/export_games.py で provenance に obake_kadoka と版。CLI の --dataset-id） |
| 10. 一局限定の KadokaEpisodeMemory                              | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成                                                                                   |
| 11. accepted / IllegalMove から粗いルール仮説を更新                    | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成                                                                                   |
| 12. EpisodeMemory を次の手番の探索へ反映                              | #216, #217     | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（次の手番の候補選択に反映。千日手・連続王手は Core の GameJudge が判定し、かどかは見ない）                             |
| 13. 終局・新規対局で EpisodeMemory を完全リセット                         | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成                                                                                   |
| 14. EpisodeMemory の更新を Thought Trace へ記録                   | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成                                                                                   |
| 15. fixed seed reproducibility                             | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（テスト）                                                                              |
| 16. KadokaDistraction（みかん等の reason code 化）                 | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成                                                                                   |
| 17. Distraction が探索 budget へ軽微に影響                          | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成                                                                                   |
| 18. EpisodeMemory と Distraction の分離                        | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成                                                                                   |
| 19. Distraction を seed/config で再現                          | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（テスト）                                                                              |
| 20. lightweight benchmark                                  | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（kadoka_benchmark.py。約 1 ms / 判断）                                                  |
| 21. Random baseline へ明確に勝ち越す                               | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（3 seed・先後入替の 60 局で 47 勝 2 敗 11 分。Wilson 下限 0.863）                                 |
| 22. Maru baseline へ僅かに勝ち越す                                 | #216, #203     | 未作成（#203 も未作成）                                                | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（まる draft 版に 60 局で 25 勝 8 敗 27 分。Wilson 下限 0.590。まるは別ブランチで、測定は KADOKA_MARU_DIR 指定） |
| 23. 通常 AI へ勝つための高性能評価関数を追加しない                              | #216           | —                                                             | 該当（禁止条項）。現時点で違反する実装は無い                                 | 充足（局所的な小さな好みだけを追加。評価関数・探索は無し）                                                        |
| 24. League balance benchmark（先後・複数 seed・version/config 記録） | #216, #428     | 未作成。`doc/specifications/LEAGUE_DIVERSITY_METRICS.md` は関連      | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（先後・複数 seed・版・設定・手数上限を summary.json に記録）                                           |
| 25. tests / docs                                           | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | tools/obake_kadoka/ と tests/obake_kadoka/ に実装（根拠は状態の列） | 達成（Python 45 件・C++ 契約検査 1 件・設計書）                                                     |

補足: 表の 1〜25 は本文の完了条件のうち、欠落の判断に必要な項目を統合したもの（本文は 30 項目。「presentation 無効」「ここ・勝敗・画像」等は同一実装のため統合）。

## 2. 設計にあるが未実装（Issue 番号つき）

- GUI の illegal 表示・再操作・画像の描画（画面側）: #87。かどか側の接続点（`KadokaPresenter.turn_events` / `result_event`）は実装済み。
- 拒否の記録と強い AI の再評価（Multi-engine Relabeling）の接続: #8。記録の形までは出している。
- Gaka など通常 AI との対戦の測定: 未実施（#216 の「通常 AI へは大きく負け越してよい」ため、必須の測定ではない）。
- 勝ち越しの閾値と数値の既定の確定: #216（実測の暫定値で運用中）。
- まる（#203）の実装は別ブランチにあり、この版の `tools/` には無い（測定は `KADOKA_MARU_DIR` で指定）。

## 3. 本文の矛盾・未確定（Issue 番号つき）

1. **教師データの扱い（#216, #6, #14）**: 本文は「Kadoka の手を教師正解として直接扱わない」と書く一方、dataset は「Core に受理された合法着手のみ」を canonical とし、Kadoka の受理手はそこに入る。Kadoka の受理手を学習教師に含めるかが未確定。
1. **棋力目標の強さ（#216）**: Random には「明確に勝ち越す」、Maru には「僅かでも継続的に勝ち越す」を求める。一方で「通常 AI へは大きく負け越してよい」と「Gaka 等にも勝てる可能性を残す」（会話要約の照合節）が並ぶ。Gaka 等の扱いと、絶対勝率の数値は実測後に決める（本文どおり未定）。
1. **retry の上限（#216, #84）**: 本文は「同じ候補を永久に再提出しない」「暴走上限は runtime 共通 protection に従う」と書く。runtime の既定上限は `max_engine_attempts_per_turn = 3`（headless_match.hpp:27）で、上限到達は `EngineAttemptLimit` による未決着。Kadoka 側で何回まで試すか、上限到達時の挙動は未定義。
1. **拒否情報の受け渡し（#216, #84, #87）**: 再現性の条件は「同一 observation/rejection sequence」だが、拒否結果を Player へどう渡すかは本文・origin/main ともに未確定（未確認）。
1. **Distraction と再現性（#216）**: 「presentation OFF でも decision 不変」と「Distraction は decision に影響（候補数・budget）」は両立するが、Distraction の ON/OFF と decision 影響の設定単位が本文に無い（`KadokaConfig` の項目名のみ）。
1. **命名の重複（#216）**: `KadokaEpisodeMemory` と既存の `tools/specialty/.../episode_state.hpp`（対局ごとの状態 I/F）の関係が未定義。
1. **#428 との衝突（#216, #428）**: #428 は「リーグ結果で各 AI を学習させる」。#216 は「対局間の持越し・永続 checkpoint 禁止」。Kadoka を #428 の対象に含めるかが未確定。
1. **依存の順序（#216, #217）**: 実装着手仕様 v2 は #217 の履歴付き局面を使うとするが、#217 は open。EpisodeMemory と千日手判定の先行実装可否が未確定。
1. **「ユーザー確定仕様ではない」節（#216）**: 本文末尾の「設計深化案」「実装着手仕様 v2」「AIの存在目的・改善判定」の評価指標候補は、本文自身が未確定と明記している。完了条件の一部（Maru への「僅かに」等）はこの節に依存する。
1. **「最弱級」と「Maru ≲ Kadoka」（#216, #203）**: 本文は「最弱級の character AI を維持」と書きつつ、相対目安で Maru より僅かに上を目標とする。Maru 側が未実装（#203）のため、比較の基準値が無い。

## 4. 確認できなかった点

- GUI（ui/）側の「ここ」表示・画像接続の画面実装: ui/ に該当が無い（#87）。
- Gaka など通常 AI への勝ち負け: 未測定。

## 承認

- 承認日: （未承認）
