# 欠落リスト: obake-kadoka

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18（実装後に状態を更新）

- AI 本体: Python 部分を実装（tools/obake_kadoka）。C++ Runtime との接続（#216）と、Random / Maru の測定は未達

- 読み方: 「未実装」は、実装が見つからなかったもの。「未確認」は、設計書や Issue 本文を読めなかったもの（実装の有無ではありません）。

- 状態: 未承認（承認欄は空。未確認の項目を確認してから、主担当が日付を書く）

- 位置づけ: [AI 構築キュー](../AI_BUILD_QUEUE.md) の手順3 の下書き。実装の根拠にはまだしない。

- 対象: Issue #216（本文の完了条件 30 項目）。子 Issue は無し（`sub_issues` が空）。本文の関連 Issue は #84 #87 #203 #6 #8 #13 #14 #16 #217 #428。

- 確認元: `git fetch -q origin` 後の origin/main。Issue は REST の `gh api` で取得（2026-12-18 時点）。

- 略称: 設計書 = `doc/` 配下、実装 = origin/main の `tools/` `engine/` `runtime/` 等。`engines/obake_kadoka/` は origin/main に存在しない。

- 注意: `doc/ai_catalog/ISSUES_251-203.md` の #216 節は 2026-12-17 時点で全項目「未実装」、「設計書: 未作成」。

## 1. 完了条件の表

| 項目                                                         | Issue          | 設計書                                                           | 実装                                                                                                                                                                                | 状態                                                                  |
| ---------------------------------------------------------- | -------------- | ------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------- |
| 1. Kadoka Player の不完全候補生成                                  | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装（engines/obake_kadoka なし）                                                                                                                                                      | 実装済み（Python。盤・持ち駒・成り・打ち）                                            |
| 2. Kadoka Brain / Thought Trace                            | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装                                                                                                                                                                               | 実装済み（Python）                                                        |
| 3. 「....ここ」「取れる」「これ沢山動く」の reason code                      | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装（台詞・reason code の文字列検索で該当なし）                                                                                                                                                   | 実装済み                                                                |
| 4. IllegalMove → 同一手番 retry が既存 Runtime 契約上で動く             | #216, #84      | `doc/specifications/PLAYER_JSON_AND_GAME_HISTORY.md`（#84 の契約） | 部分: `runtime/src/turn_runner.cpp` が IllegalMove を返す。`runtime/src/headless_match.cpp:153` が `max_engine_attempts_per_turn`（既定3、`headless_match.hpp:27`）で再試行。拒否理由を Engine へ返す経路は未確認 | 部分（Python の play_turn で実装。C++ Runtime の判定器は未接続 #216）                |
| 5. GUI で「ここ」/勝敗発言/画像表示を接続                                  | #216, #87      | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装（#87 の illegal 表示は未実装。ui/ に該当なし）                                                                                                                                               | 部分（presentation の変換のみ。UI は未接続 #87）                                  |
| 6. presentation 無効時は演出なしで再計算                               | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装                                                                                                                                                                               | 実装済み（テストあり）                                                         |
| 7. headless league に参加                                     | #216, #84      | doc/ai/OBAKE_KADOKA_V1.md                                     | 基盤あり: `runtime/include/kadoka/runtime/headless_match.hpp`、`tools/ai_league/`。Kadoka の参加登録は未実装                                                                                     | 部分（play_game・run_baseline・games.jsonl。Core 判定器未接続のため league 実行は未確認） |
| 8. legal game data と rejected telemetry を分離                | #216, #6       | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装。TurnStatus::IllegalMove と illegal 件数カウンタ（headless_match.hpp:44-45）はあるが、rejected の別 sidecar 保存は見つからず                                                                           | 部分（telemetry の分離。sidecar 保存は未実装）                                    |
| 9. Dataset Registry の provenance へ接続                       | #216, #13, #14 | `doc/training/DATASET_REGISTRY_V1.md`                         | 基盤あり: `tools/dataset_registry/`（#13 は closed）。Kadoka の provenance 接続は未実装                                                                                                          | 部分（games.jsonl まで。export_games の実行は Core 接続後）                       |
| 10. 一局限定の KadokaEpisodeMemory                              | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装。名前の近いものとして `tools/specialty/include/kadoka/specialty/episode_state.hpp`（対局ごとの状態の共通I/F）があるが別物で未確認                                                                              | 実装済み                                                                |
| 11. accepted / IllegalMove から粗いルール仮説を更新                    | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装                                                                                                                                                                               | 実装済み                                                                |
| 12. EpisodeMemory を次の手番の探索へ反映                              | #216, #217     | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装。#217（履歴付き SearchRequest）は open                                                                                                                                                | 部分（次の手番の候補選択に反映。千日手等の #217 依存は未実装）                                  |
| 13. 終局・新規対局で EpisodeMemory を完全リセット                         | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装                                                                                                                                                                               | 実装済み                                                                |
| 14. EpisodeMemory の更新を Thought Trace へ記録                   | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装                                                                                                                                                                               | 実装済み                                                                |
| 15. fixed seed reproducibility                             | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装                                                                                                                                                                               | 実装済み（テスト）                                                           |
| 16. KadokaDistraction（みかん等の reason code 化）                 | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装                                                                                                                                                                               | 実装済み                                                                |
| 17. Distraction が探索 budget へ軽微に影響                          | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装                                                                                                                                                                               | 実装済み                                                                |
| 18. EpisodeMemory と Distraction の分離                        | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装                                                                                                                                                                               | 実装済み                                                                |
| 19. Distraction を seed/config で再現                          | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装                                                                                                                                                                               | 実装済み（テスト）                                                           |
| 20. lightweight benchmark                                  | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装（tools・engine・runtime・ui・tests で lightweight / microbenchmark / obake_kadoka / KadokaPlayer を検索し該当なし）                                                                          | 実装済み                                                                |
| 21. Random baseline へ明確に勝ち越す                               | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装（Kadoka 本体なし）。Random 側 baseline suite は未確認                                                                                                                                     | 未達（Core 判定器未接続のため測定なし）                                              |
| 22. Maru baseline へ僅かに勝ち越す                                 | #216, #203     | 未作成（#203 も未作成）                                                | 未実装。`engines/obake_maru/` は origin/main に無い（#203 は未実装）                                                                                                                            | 未達（#203 の仮の相手のみ。測定なし）                                               |
| 23. 通常 AI へ勝つための高性能評価関数を追加しない                              | #216           | —                                                             | 該当（禁止条項）。現時点で違反する実装は無い                                                                                                                                                            | 充足                                                                  |
| 24. League balance benchmark（先後・複数 seed・version/config 記録） | #216, #428     | 未作成。`doc/specifications/LEAGUE_DIVERSITY_METRICS.md` は関連      | 未実装。#428 は open                                                                                                                                                                   | 未達（測定なし。Core 判定器の接続後）                                               |
| 25. tests / docs                                           | #216           | doc/ai/OBAKE_KADOKA_V1.md                                     | 未実装（`tests/` に Kadoka 系テストなし）                                                                                                                                                     | 実装済み（テスト 33 件・設計書 doc/ai/OBAKE_KADOKA_V1.md）                        |

補足: 表の 1〜25 は本文の完了条件のうち、欠落の判断に必要な項目を統合したもの（本文は 30 項目。「presentation 無効」「ここ・勝敗・画像」等は同一実装のため統合）。

## 2. 設計にあるが未実装（Issue 番号つき）

- Kadoka Player 全体（候補生成・Brain・Thought Trace・EpisodeMemory・Distraction・Config）: #216。配置案 `engines/obake_kadoka/` は origin/main に存在しない。
- GUI の illegal 表示・再操作: #87（完了条件すべて未実装）。
- Maru 側の基準（比較相手）: #203（`engines/obake_maru/` 無し）。
- 探索の履歴付き共通契約（EpisodeMemory の探索反映・千日手・連続王手に必要）: #217（open）。
- TrainingRecord schema v1（legal game data と rejected telemetry の分離、provenance の基礎）: #6（未実装。`TrainingRecord` は見つからず）。
- Multi-engine relabeling（strong-engine relabel による gap 分析）: #8 は relabel API が実装済み（`tools/relabeler/`）。ただし Kadoka の trace との接続は未実装。
- 学習ループ（league 結果から各 AI を学習）: #428（open）。本文の「一局限定・永続学習禁止」と衝突する可能性あり（後述）。
- 賢者メリースライム等の公式 AI の統合 I/F: #16（未実装）。League 比較対象に含まれる。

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

- lightweight benchmark: Issue #216 本文（完了条件・テスト節の microbenchmark）を読了し、実装は未検出（表の 20 番）。Random/Maru の baseline suite の有無: 未確認（今回の検索対象外）。
- GUI（ui/）側の「ここ」表示・画像接続の有無: ui/ に該当語が無いことは確認したが、詳細は未確認。
- runtime が拒否理由を同一手番の再試行に渡すか: 未確認（headless_match.cpp の再試行ループは確認、引数の確認は未実施）。

## 承認

- 承認日: （未承認）
