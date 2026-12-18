# 欠落リスト: obake-maru

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18

- AI 本体: 未作成（キュー未着手のため、このリストの「未実装」が実装の全体になります）

- 読み方: 「未実装」は、実装が見つからなかったもの。「未確認」は、設計書や Issue 本文を読めなかったもの（実装の有無ではありません）。

- 状態: 未承認（承認欄は空。未確認の項目を確認してから、主担当が日付を書く）

- 位置づけ: [AI 構築キュー](../AI_BUILD_QUEUE.md) の手順3 の下書き。実装の根拠にはまだしない。

- 対象: Issue #203「おばけ まる: 不完全な局所推論で指す intentionally weak Obake AI を設計・実装する」

- 確認元: origin/main（`git fetch -q origin` 後）。Issue は REST（`gh api`）で取得。

- 確認日: 2026-12-18

- 注記: #203 に `sub_issues`（子 Issue）は無し。本文中の関連 Issue は「Related」行の番号を対象にした。

- 注記: origin/main に `engines/` ディレクトリは無い（README.md:65 は `engines/` を挙げるが、実体は未作成）。

## 1. 完了条件の表（#203 本文の 22 項目）

凡例: 設計書 = doc/ 配下。実装 = origin/main の tools/ か engine/ 等のパス。「未実装」= 該当コードなし。

| 項目                                                            | Issue           | 設計書                                                                         | 実装                                                                               | 状態                                 |
| ------------------------------------------------------------- | --------------- | --------------------------------------------------------------------------- | -------------------------------------------------------------------------------- | ---------------------------------- |
| 1. `engines/obake_maru/` の責務と public/internal 境界を文書化          | #203            | 未作成（doc/architecture/ARCHITECTURE.md に計画のみ）                                 | 未実装（engines/ 無し）                                                                 | 未着手                                |
| 2. 不完全候補生成 + naive local scorer v1                            | #203            | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 3. Maru Brain が feature contribution と total score を生成        | #203            | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 4. 正しい駒価値表なし・盤面上の abundance/scarcity を素朴に知覚                   | #203            | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 5. 「歩はたくさんいるのだ！」を表現                                           | #203 / #87      | 未作成                                                                         | 未実装（ui/ に該当語なし）                                                                  | 未着手                                |
| 6. Thought Trace が candidate・contribution・reason code・選択結果を記録 | #203            | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 7. Fruit Thought（りんご/なし）が有限 budget を消費                        | #203            | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 8. budget 不足時、Fruit Thought により候補評価が途中終了し得る                   | #203            | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 9. Fruit Thought の発火・消費量・結果が固定 seed/limits で再現                | #203            | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 10. distraction の発話文変更が budget 消費・着手列に影響しない                   | #203            | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 11. reason code から発話へ変換し、文言変更が decision に影響しない                | #203 / #87      | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 12. strong-engine relabel 後に Maru belief と評価の gap を分析         | #203 / #8       | #8: doc/ai/MULTI_ENGINE_RELABELING_V1.md（#203 側は未作成）                        | 実装済み（tools/relabeler/include/kadoka/relabel/relabeler.hpp。完了条件との照合は未確認）          | 一部（設計あり。#8 は open のため完了条件との照合は未確認） |
| 13. 固定 seed で再現（候補列）                                          | #203            | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 14. Maru が意図的に illegal action を提案できる                          | #203 / #84      | 未作成（Obake 規則は doc/architecture/ARCHITECTURE.md）                             | Maru 側は未実装。Runtime 側の経路は runtime/src/turn_runner.cpp:34（TurnStatus::IllegalMove） | 一部                                 |
| 15. Runtime/Core が拒否し canonical state を維持                     | #203 / #84      | doc/architecture/ARCHITECTURE.md（Obake 規則）                                  | runtime/src/turn_runner.cpp（汎用経路）。Maru 固有テストは未実装                                 | 一部                                 |
| 16. retry で同一候補の無限反復を防ぐ                                       | #203            | 未作成                                                                         | 未実装（MaruRetryState 想定のみ）                                                         | 未着手                                |
| 17. 勝敗・駒損失の character event hook を接続                          | #203 / #87      | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 18. 指定 3 セリフを presentation 側で表現                               | #203 / #87      | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 19. presentation ON/OFF が AI decision に影響しない                  | #203            | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 20. Maru 由来 game/rejected-action を provenance 付きでデータ化できる設計を固定 | #203 / #6 / #13 | #13 は doc/training/DATASET_REGISTRY_V1.md（#13 は closed）。#6 は読了（Issue 本文を確認） | Dataset Registry は tools/dataset_registry/。TrainingRecord（#6）は未実装                | 一部                                 |
| 21. tests                                                     | #203            | 未作成                                                                         | 未実装                                                                              | 未着手                                |
| 22. docs                                                      | #203            | 未作成                                                                         | 未実装                                                                              | 未着手                                |

補足: 完了条件 1〜22 は、doc/ai_catalog/ISSUES_251-203.md:1069〜1091 の記載と項目数・内容が一致している。

## 2. 設計にあるが未実装（関連 Issue 番号つき）

本文が依存する上位・関連 Issue の状態（open/closed と、実装の有無）。

| Issue                                | 状態   | 設計書                                                                                                | 実装（origin/main）                                                                                 | #203 との関係                        |
| ------------------------------------ | ---- | -------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------- | -------------------------------- |
| #84 Player API v1                    | open | doc/specifications/PLAYER_JSON_AND_GAME_HISTORY.md、doc/ai/integration/PLAYER_OBSERVATION_PARSER.md | runtime/src/player_api.cpp、ai_package/src/json_player_observation_parser.cpp あり（完了判定は未確認）       | 観測局面・action 契約の基盤                |
| #85 Game History Record v1           | open | doc/specifications/GAME_HISTORY_RECORD.md                                                          | runtime/src/game_history.cpp あり（完了判定は未確認）                                                       | 対局履歴・rejected action 記録の基盤       |
| #87 UI 違法手表示・再操作                     | open | 読了（Issue 本文を確認）                                                                                    | 未実装（ui/ ディレクトリ無し。違法手表示の参照なし）                                                                    | 発話・違法手 UI の受け口                   |
| #6 TrainingRecord schema v1          | open | 読了（Issue 本文を確認）                                                                                    | TrainingRecord の実装なし（未実装）                                                                       | provenance・rejected action の共通形式 |
| #8 Multi-engine Relabeling           | open | doc/ai/MULTI_ENGINE_RELABELING_V1.md                                                               | 実装済み（tools/relabeler/include/kadoka/relabel/relabeler.hpp。完了条件との照合は未確認）                         | 項目 12（gap 分析）                    |
| #14 Training Recipe / source weight  | open | doc/training/TRAINING_RECIPE_V1.md、doc/specifications/DATASET_RECIPE_RESOLVER.md                   | 実装済み（tools/training_recipe/include/kadoka/training/training_recipe.hpp。完了条件との照合は未確認）            | 「Maru 由来データを採用するか」の決定            |
| #22 共通メタデータ項目                        | open | doc/specifications/AI_MODEL_METADATA.md                                                            | 一部（tools/family_metadata/script/validate_metadata.py: kadoka.ai_metadata.v1 の検査のみ。完了条件との照合は未確認） | version/config/seed の共通化         |
| #49 Dataset Transformer I/F          | open | doc/specifications/DATASET_TRANSFORMER.md                                                          | tools/dataset_registry/include/kadoka/dataset/dataset_transformer.hpp あり（完了判定は未確認）              | relabel 後の派生 Dataset             |
| #68 リーグ多様性 Metrics v1                | open | doc/specifications/LEAGUE_DIVERSITY_METRICS.md                                                     | tools/dataset_registry/src/league_diversity_metrics.cpp あり（完了判定は未確認）                            | 「Maru の多様性寄与」測定                  |
| #217 history-aware SearchRequest・千日手 | open | doc/specifications/SEARCH_REQUEST_V1.md、doc/specifications/REPETITION_ADJUDICATION.md              | 実装済み（engine/include/kadoka/engine.hpp の SearchRequest / SearchHistoryView。千日手との統合は未確認）          | 実装着手 v2 が参照                      |
| #16 賢者メリースライム統合 I/F                  | open | 読了（Issue 本文を確認）                                                                                    | 未実装（engine/・tools/ に該当コードなし）                                                                    | 関連 Issue 列挙のみ。関係の具体は本文に無い        |
| #428 対戦からの学習（終局ごと等）                  | open | 読了（Issue 本文を確認）                                                                                    | 一部（tools/league_learning/ にファイルあり。完了条件との照合は未確認）                                                 | 「AIの存在目的・改善判定」節が参照する評価の土台        |

閉じている関連 Issue: #13（Dataset Registry、closed）、#34（Match Scheduler、closed）、#36（Match Result Store、closed）。

## 3. 本文の矛盾・未確定（Issue 番号つき）

01. **合法手の扱い（#203 内部）**: 「完全な legal list 依存なし」「完全な合法手生成器を Maru 内部へ複製しない」（非対象）と、「実装着手仕様 v2」の「#217 の合法手・終局判定を使用」が、字面では衝突する。Core 側の合法判定だけを使うのか、Maru が候補生成に合法手を使ってよいのかを明記する必要がある（#203、#217）。
02. **上限到達時の扱い（#203）**: 「違法手だけを理由に敗北させない」と「safety 上限到達時の扱いは match/runtime 共通方針に従う」。共通方針がどの Issue・文書か本文に無く、未確定（#84、#85、#203）。
03. **命名の不一致（#203）**: 概念図の `strong_piece_bias` は、特徴一覧（abundance_bias / scarcity_bias）に無い。どちらかに統一が必要。
04. **係数・閾値（#203）**: naive score の係数、maru_intuition（seed noise）の幅は「本文に具体値の記載なし」。catalog も同じ判断（doc/ai_catalog/ISSUES_251-203.md:1100）。
05. **Fruit Thought の budget 単位（#203）**: 「step budget」「時間/step budget」「turn budget」が混在し、単位と既定値が未定義。
06. **評価指標・採用条件（#203 の「AIの存在目的・改善判定」節）**: 閾値は「実測後に定義」、指標は「候補」でユーザー確定ではないと本文が明記。実測方法・閾値は未確定（#203、#428）。
07. **追記節の扱い（#203）**: 「設計深化案」「実装着手仕様 v2」は本文が「未確定の実装提案」と明記。完了条件として採用するかは未確定。
08. **ユーザー発言の照合（#203）**: 「過去のユーザー発言との照合（会話要約に基づく）」は会話要約由来。一次の確定指示として扱えるかは未確認。
09. **配置の前提（#203 と README/ARCHITECTURE）**: README.md:65 は `engines/` を個別 AI 実装の置き場として挙げるが、origin/main に `engines/` は無い。#203 の配置案 `engines/obake_maru/` は、先に配置ルールの確定が必要（#203、README.md）。
10. **Thought Trace の粒度（#203）**: 「原則として取った駒種の正しい価値差を知らない」の「原則として」の例外条件が無い。例外を許すかどうかは未確定（#203）。
11. **テスト・docs の完了条件が抽象的（#203）**: 完了条件 21・22（tests、docs）に対象・基準の記載が無い（#203）。
12. **子 Issue の有無**: `gh api .../issues/203/sub_issues` は空。本文の「子 Issue」指定は無く、関連 Issue 列挙（#84 #85 #87 #22 #6 #8 #13 #14 #16 #34 #36 #49 #68）のみ確認した（#203）。

## 4. 確認できなかった項目（未確認）

- #8、#14、#22、#217、#428 は Issue 本文を読了（2026-12-18）。実装ファイルは §2 に記載したが、完了条件との照合は未確認。#87、#6、#16 は本文を読了し、実装は §2 のとおり未実装と確認。
- #84、#85、#49、#68 の実装が完了条件を満たすか（ファイルの存在のみ確認。テストは未確認）。
- ui/ 配下の違法手 UI 実装（#87）は、ui/ ディレクトリが origin/main に無いことを確認（未実装）。

## 5. 結論（短く）

- 完了条件 22 項目はすべて「未実装」または「一部」。Maru 固有の実装・設計書（engines/obake_maru/、doc/ 配下の #203 設計書）は origin/main に存在しない。
- 上位の基盤（#84 Player API、#85 Game History、Runtime の IllegalMove 経路）は既存コードが見つかるが、完了判定は未確認。
- 優先して決めるべき未確定は、§3 の 1（合法手の扱い）、2（上限到達時の扱い）、4（係数・閾値）。

## 承認

- 承認日: （未承認）

## 6. 実装後の更新（2026-12-18、#203）

- 実装: `engines/obake_maru/`（ライブラリ `kadoka_shogi_obake_maru`）。設計書は [OBAKE_MARU_V1](../../ai/OBAKE_MARU_V1.md)。
- 完了条件 1〜21 は、設計書の対応表のとおり実装とテストがあります（テスト: `obake_maru_engine_test`、`obake_maru_runtime_test`）。
- 未了（依存）: 上限到達時の扱い（#84、#85）、Relabeler 接続（#8）、TrainingRecord 統合（#6）、UI の発話・違法手表示（#87）、共通メタデータ（#22）。
- 未確認だった項目（§3 の 01 と 04 など）は、設計書の「未了・依存・未決」に決定と理由を書きました。承認欄は未承認のままです。
- 王手対応（#216 の報告）: 王手を受けた時は、王手を解く候補だけを候補生成の段階で残しました（王手中の違法提案は 0 件）。王手を解く手への加点（`check_response_bonus`、#203 仮の値）を追加しました。違法率の 5〜25% の帯は根拠が無いため削除しました（設計書の「違法手の意図的な割合」を参照）。まると対局の結果は `obake_maru_match` で測りました。かどかとの勝ち越しは依存: #216。
- 停止と勝ち越し（#203 の続き）: 拒否からの同一手番内の学習を追加しました。既定値の試行上限停止は 19 局（二歩 58 件、仮の値 #203）です。上限到達の扱いは依存: #84・#85。かどかとの勝ち越しは #216 の判定で、現在は勝ち越していません（設計書の「まるの対局結果」を参照）。
