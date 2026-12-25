# 欠落リスト: obake-kadoka

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-25

- AI 本体: 未作成（キュー未着手のため、このリストの「未実装」が実装の全体になります）

- 読み方: 「未実装」は、実装が見つからなかったもの。「未確認」は、設計書や Issue 本文を読めなかったもの（実装の有無ではありません）。

- 状態: 段階 1 と段階 2 を実装し、ルール仮説（完了条件 11）を追加（設計 [OBAKE_KADOKA_V1](../../ai/OBAKE_KADOKA_V1.md)）。表は 2026-12-25 時点の実装に合わせた。承認欄は変えていない

- 位置づけ: [AI 構築キュー](../AI_BUILD_QUEUE.md) の手順3 の下書き。実装の根拠にはまだしない。

- 対象: Issue #216（本文の完了条件 30 項目）。子 Issue は無し（`sub_issues` が空）。本文の関連 Issue は #84 #87 #203 #6 #8 #13 #14 #16 #217 #428。

- 確認元: `git fetch -q origin` 後の origin/main。Issue は REST の `gh api` で取得（2026-12-18 時点）。

- 略称: 設計書 = `doc/` 配下、実装 = origin/main の `tools/` `engine/` `runtime/` 等。`engines/obake_kadoka/` は origin/main に存在しない。

- 注意: `doc/ai_catalog/ISSUES_251-203.md` の #216 節は 2026-12-17 時点で全項目「未実装」、「設計書: 未作成」。

## 1. 完了条件の表

| 項目 | Issue | 設計書 | 実装 | 状態 |
| --- | --- | --- | --- | --- |
| 1. Kadoka Player の不完全候補生成 | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | `tools/obake_kadoka/`（段階 1） | 済 |
| 2. Kadoka Brain / Thought Trace | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | `KadokaChoice`（理由・気散らし・仮説キー）。Thought Trace の詳細（寄与・再試行番号・版）は未実装 | 部分 |
| 3. 「....ここ」「取れる」「これ沢山動く」の reason code | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | `selected_here` `can_capture` `many_places` を実装。「....ここ」は presentation の台詞へ変換（`presentation_lines`） | 済 |
| 4. IllegalMove → 同一手番 retry が既存 Runtime 契約上で動く | #216, #84 | `doc/specifications/PLAYER_JSON_AND_GAME_HISTORY.md` | headless で動作（`KadokaEngine` と `observe_move_feedback`、段階 2）。拒否理由は `ActionResult` で受ける（決定済み） | 済（headless） |
| 5. GUI で「ここ」/勝敗発言/画像表示を接続 | #216, #87 | [設計](../../ai/OBAKE_KADOKA_V1.md) | 台詞の文字列のみ。`ui/` に Kadoka の画面が無く、画像と勝敗の接続は未実装 | 未着手 |
| 6. presentation 無効時は演出なしで再計算 | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | `presentation_enabled` で台詞を空にし、提案は変えない（テスト済み） | 済 |
| 7. headless league に参加 | #216, #84 | [設計](../../ai/OBAKE_KADOKA_V1.md) | `make_kadoka_participant` と `measure_against` を実装。league の定期実行への本登録は未実装 | 部分 |
| 8. legal game data と rejected telemetry を分離 | #216, #6 | `doc/specifications/`（#6 は未作成） | 未実装。TrainingRecord（#6）が依存先で、仕様不足（#216） | 仕様不足（#6 未実装） |
| 9. Dataset Registry の provenance へ接続 | #216, #13, #14 | `doc/training/DATASET_REGISTRY_V1.md` | 接続先（`tools/dataset_registry/`）はあるが、Kadoka の provenance 登録は未実装 | 未着手 |
| 10. 一局限定の `KadokaEpisodeMemory` | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | 段階 2 で実装（拒否の減点、受理の計数） | 済 |
| 11. accepted / IllegalMove から粗いルール仮説を更新 | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) のルール仮説の節 | 型（駒種・相対方向・取る有無）ごとの拒否と受理の回数から評価値を作る（`hypothesis_weight`）。テスト済み | 済 |
| 12. EpisodeMemory を次の手番の探索へ反映 | #216, #217 | [設計](../../ai/OBAKE_KADOKA_V1.md) | 候補の総合点へ反映（減点と仮説）。#217 の履歴付き探索（千日手・連続王手）は未接続 | 部分（#217 依存） |
| 13. 終局・新規対局で EpisodeMemory を完全リセット | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | `reset_episode` で記憶と仮説を空へ戻す（テスト済み） | 済 |
| 14. EpisodeMemory の更新を Thought Trace へ記録 | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | 未実装（Thought Trace に記憶の内容が無い） | 未着手 |
| 15. fixed seed reproducibility | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | 提案列の再現を試験で確認（段階 1 から） | 済 |
| 16. KadokaDistraction（みかん等の reason code 化） | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | `mikan` `window` `sound` を実装（段階 2） | 済 |
| 17. Distraction が探索 budget へ軽微に影響 | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | `budget_scale` を返すだけ。探索予算への接続は headless の探索器に口が無く未実装 | 部分 |
| 18. EpisodeMemory と Distraction の分離 | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | 別の乱数で分離し、試験で確認（段階 2） | 済 |
| 19. Distraction を seed/config で再現 | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | 試験で確認（段階 2） | 済 |
| 20. lightweight benchmark | #216 | — | 未実装 | 未着手 |
| 21. Random baseline へ明確に勝ち越す | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) の判断記録 | 測定済み（40 局、勝ち 0、引き分け 40、負け 0）。未達。候補（駒打ち・成り・王手）の追加が必要 | 未達 |
| 22. Maru baseline へ僅かに勝ち越す | #216, #203 | — | `engines/obake_maru/` が無い（#203 未実装）。仕様不足（#203 依存） | 仕様不足（#203） |
| 23. 通常 AI へ勝つための高性能評価関数を追加していない | #216 | — | 該当（禁止条項）。現時点で違反する実装は無い | 充足（検査対象外） |
| 24. League balance benchmark（先後・複数 seed・version/config 記録） | #216, #428 | `doc/specifications/LEAGUE_DIVERSITY_METRICS.md` | 先後交互の `measure_against` と config hash は実装。複数 seed の集計と #428 の運用は未実装 | 部分 |
| 25. tests / docs | #216 | [設計](../../ai/OBAKE_KADOKA_V1.md) | 試験は `obake_kadoka_player_test` と `obake_kadoka_league_test`。設計書を更新済み | 部分 |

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

01. **教師データの扱い（#216, #6, #14）**: 本文は「Kadoka の手を教師正解として直接扱わない」と書く一方、dataset は「Core に受理された合法着手のみ」を canonical とし、Kadoka の受理手はそこに入る。Kadoka の受理手を学習教師に含めるかが未確定。
02. **棋力目標の強さ（#216）**: Random には「明確に勝ち越す」、Maru には「僅かでも継続的に勝ち越す」を求める。一方で「通常 AI へは大きく負け越してよい」と「Gaka 等にも勝てる可能性を残す」（会話要約の照合節）が並ぶ。Gaka 等の扱いと、絶対勝率の数値は実測後に決める（本文どおり未定）。
03. **retry の上限（#216, #84）**: 本文は「同じ候補を永久に再提出しない」「暴走上限は runtime 共通 protection に従う」と書く。runtime の既定上限は `max_engine_attempts_per_turn = 3`（headless_match.hpp:27）で、上限到達は `EngineAttemptLimit` による未決着。Kadoka 側で何回まで試すか、上限到達時の挙動は未定義。
04. **拒否情報の受け渡し（#216, #84, #87）**: 再現性の条件は「同一 observation/rejection sequence」だが、拒否結果を Player へどう渡すかは本文・origin/main ともに未確定（未確認）。
05. **Distraction と再現性（#216）**: 「presentation OFF でも decision 不変」と「Distraction は decision に影響（候補数・budget）」は両立するが、Distraction の ON/OFF と decision 影響の設定単位が本文に無い（`KadokaConfig` の項目名のみ）。
06. **命名の重複（#216）**: `KadokaEpisodeMemory` と既存の `tools/specialty/.../episode_state.hpp`（対局ごとの状態 I/F）の関係が未定義。
07. **#428 との衝突（#216, #428）**: #428 は「リーグ結果で各 AI を学習させる」。#216 は「対局間の持越し・永続 checkpoint 禁止」。Kadoka を #428 の対象に含めるかが未確定。
08. **依存の順序（#216, #217）**: 実装着手仕様 v2 は #217 の履歴付き局面を使うとするが、#217 は open。EpisodeMemory と千日手判定の先行実装可否が未確定。
09. **「ユーザー確定仕様ではない」節（#216）**: 本文末尾の「設計深化案」「実装着手仕様 v2」「AIの存在目的・改善判定」の評価指標候補は、本文自身が未確定と明記している。完了条件の一部（Maru への「僅かに」等）はこの節に依存する。
10. **「最弱級」と「Maru ≲ Kadoka」（#216, #203）**: 本文は「最弱級の character AI を維持」と書きつつ、相対目安で Maru より僅かに上を目標とする。Maru 側が未実装（#203）のため、比較の基準値が無い。

## 4. 確認できなかった点

- lightweight benchmark: Issue #216 本文（完了条件・テスト節の microbenchmark）を読了し、実装は未検出（表の 20 番）。Random/Maru の baseline suite の有無: 未確認（今回の検索対象外）。
- GUI（ui/）側の「ここ」表示・画像接続の有無: ui/ に該当語が無いことは確認したが、詳細は未確認。
- runtime が拒否理由を同一手番の再試行に渡すか: 未確認（headless_match.cpp の再試行ループは確認、引数の確認は未実施）。

## 承認

- 承認: 主担当 / 承認日: 2026-12-22
- 決めた仕様: 拒否情報は `runtime::ActionResult` で受ける。再試行上限は Kadoka 側 3 回（直前拒否のみ除外。上限到達後は呼び出し側の合法手一覧から選ぶ）。数値は手で決める。league の結果で自動更新しない（`adjust_config_from_league` は削除）。Distraction は段階 2 以降。
- 段階 1 の実装: `tools/obake_kadoka/`、`tests/obake_kadoka_player_test.cpp`。段階 2 以降（表の 2 から 25 の多く）は未実装のまま。
