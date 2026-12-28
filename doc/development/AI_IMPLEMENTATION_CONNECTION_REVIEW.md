# 全公式AIの実装接続仕様と設計欠落レビュー

- 目的: 全公式AI（名前付き103体、名前なし手法単体59体）を、既存の Engine・ParticipantRegistry・[AI 構築キュー](AI_BUILD_QUEUE.md) の契約に接続するための共通仕様と、設計欠落の一覧を示します。
- 状態: 下書き（全体未承認）
- 最終確認日: 2026-12-28

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。承認欄は空のままです。承認は主担当が行います。

## 要約

全 AI の接続仕様は、既存の `kadoka::shogi::Engine`、`ParticipantRegistry`、AI 構築キューの規則に従います。新しい共通契約は作りません。本ページは、その規則を全 AI に当てはめた場合の共通部分（第2章）と、共通の設計欠落（第3章、K-01〜K-14）を示します。

AI ごとの照合、接続、登録、fixture、学習プロファイルは、[全公式AIの接続計画](AI_CONNECTION_PLANS.md) にあります（165体）。接続計画は提案であり、主担当の承認はまだです。

## 1. 確認した既存契約

| 契約                  | 所在                                                                                                                                            | 本ページで使う内容                                                                                                                                                                                                                                         |
| ------------------- | --------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Engine              | `engine/include/kadoka/engine.hpp`                                                                                                            | `SearchRequest{const Position&, SearchLimits, SearchHistoryView}`、`SearchResult{best_move, score_cp, nodes, depth, info, action}`。履歴は借用で、空・末尾不一致は既定 adapter が拒否します。`history_aware()` は、実際に履歴を使う場合だけ true です。既定 adapter は履歴を検証するだけで、千日手の探索は保証しません。 |
| ParticipantRegistry | `tools/kadoka_best/include/kadoka/best/participant_registry.hpp`、[Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md)                              | family は ASCII token です。実際の participant ID は 8 field からの sha256 です。`pure_*` は family 候補であり、ID そのものではありません。                                                                                                                                        |
| 学習テンプレート            | `tools/training_recipe/include/kadoka/training/training_template_registry.hpp`、`tools/league_learning/learning_profile.py`、`adoption_gate.py` | 学習型 AI の学習プロファイルと採用 gate の既存基盤です。                                                                                                                                                                                                                 |
| 構築キュー               | [AI 構築キューと並列担当の手順](AI_BUILD_QUEUE.md)                                                                                                         | 共通部分、キュー順、欠落リストの承認手順、完了の定義です。承認手順は変えません。                                                                                                                                                                                                          |
| 手法単体の台帳             | [手法単体AI（Tomiya pure）の構築キュー](PURE_TECHNIQUE_AI_QUEUE.md)、[名前なしReference AIの個別設計（#474〜#489）](PURE_REFERENCE_AI_DESIGN.md)                       | 名前なし59候補の識別子と、個別設計の有無です。                                                                                                                                                                                                                          |
| 名簿                  | [第1次 Tomiya AI リーグ 参加者名簿](FIRST_LEAGUE_ROSTER.md)                                                                                             | 名前付き103体と名前なし59体の一覧です。                                                                                                                                                                                                                            |

## 2. 実装接続の共通仕様

全 AI は、次の共通仕様に従って接続します。個別の AI で違う方針を取る時は、欠落リストに理由を書き、主担当が承認します。

1. **Engine 接続**: 各 AI は、既存の `Engine` 派生、または既存の外部エンジン adapter を使います。AI 独自の評価値は、`score_cp` と混同しません。校正できる場合だけ `score_cp` へ変換します。固有の目的値は、別の trace に残します。`SearchResult` に存在しない seed・cancel・version は、勝手に追加しません。設定と実行 context で管理します。共通の変更は、別 Issue で承認を得ます（K-04）。
2. **履歴の扱い**: `SearchRequest` の参照・span を、対局の後に保存しません。永続化するのは、所有する局面表現と履歴 key です。履歴が必要な AI は、legacy overload で偽の履歴を作りません。対応可否を明示します（K-02、K-03）。
3. **終局と合法手**: 終局時は、既存の `EngineAction` と対局側の規約を使います。合法手が無い時に `Move{}` を返すことを、合法な fallback とみなしません。通常の局面では、予算の開始前に合法な fallback を確保します。意図的な誤ルールの AI は、既存の候補拒否の契約を優先します。隠れた合法手の選択で、キャラクターを変えません。
4. **学習型**: 学習型は、固有の目的・データ選択・採用 gate を設定します。非学習型に、学習を強制しません。悪手ラベルは、判定元を付けた教師候補です。共通の正解とはみなしません（[#52](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/52)・[#297](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/297)）。
5. **欠落リスト**: 各 AI の欠落リストには、既存のファイルと型、追加予定のモジュール、依存、固有アルゴリズムの fixture、データ形式、予算停止、リーグ登録、学習の有無を書きます。既存設計の省略は、承認なしに行いません。
6. **ParticipantRegistry 登録**: 登録は、family、`kind`、`layer`、`model_id`、`model_version`、`search_config_hash`、`orchestrator_config_hash`、`time_control_config_hash` を既存仕様に従って設定します。participant ID は、8 field からの sha256 で作ります。

## 3. 設計欠落一覧

### 3.1 共通の欠落（K 番号）

| 番号   | 欠落                                                                                                                                            | 状態                                                                                    |
| ---- | --------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------- |
| K-01 | 共通部分（リーグ対局の時間切れの修正、駒損と玉の安全度のコマンド）への依存。状態は構築キューで確認します。                                                                                         | 残り（[AI 構築キュー](AI_BUILD_QUEUE.md)）                                                     |
| K-02 | AI ごとの履歴の要否。                                                                                                                                  | 解消（接続計画の第5章）                                                                          |
| K-03 | 履歴を使えない場合の legacy overload の方針。偽の履歴を作りません。                                                                                                    | 解消（共通仕様2と接続計画の第2章）                                                                    |
| K-04 | 評価値の校正、固有の目的値の trace、中断と seed の共通口。                                                                                                           | 残り（起票案 N-3）                                                                           |
| K-05 | 予算の開始前に合法 fallback を確保する共通関数。                                                                                                                 | 残り（起票案 N-4）                                                                           |
| K-06 | AI ごとの学習の有無と学習プロファイル。                                                                                                                         | 解消（接続計画の第6章）。固有指標の採用判定は起票案 N-1                                                        |
| K-07 | family token の一覧と登録の規則。                                                                                                                       | 一覧は解消（接続計画の第5章）。登録 helper は起票案 N-5                                                    |
| K-08 | 手法単体の件数が、目次の重複した表で 59 件と 86 件に分かれています。                                                                                                        | 残り（[目次](../README.md)。本 Issue の範囲外）                                                   |
| K-09 | 個別設計にある18件の識別子が台帳にありません。                                                                                                                      | 解消（engine・test・match の名前で、候補ではありません）                                                  |
| K-10 | 名前なし候補の個別設計の有無。                                                                                                                               | 解消（16体の個別設計と [43候補の仕様](PURE_43_CANDIDATE_SPEC.md) で59体）                               |
| K-11 | 賢者メリースライムが依存する部品。                                                                                                                             | 解消（[#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443) の技術受入経路に記載があります） |
| K-12 | [#493](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/493) と [#428](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/428) の内容の照合。 | 解消（接続計画の第2章と第3章に反映）                                                                   |
| K-13 | AI ごとの接続の欠落表。                                                                                                                                 | 接続計画は解消。Issue 本文全体と突き合わせた欠落リストは、先頭10体だけです（[一覧](GAP_LISTS.md)）                         |
| K-14 | 違法手の拒否と再試行の Player 境界。                                                                                                                        | 残り（起票案 N-2）                                                                           |

### 3.2 台帳に無い識別子（K-09、18件）

`pure_annealing_engine`、`pure_best_first`、`pure_best_first_core_test`、`pure_best_first_match_test`、`pure_best_first_search_test`、`pure_flat_monte_carlo_league`、`pure_flat_monte_carlo_match_test`、`pure_flat_monte_carlo_test`、`pure_simulated_annealing_match`、`pure_simulated_annealing_test`、`pure_tabu_engine`、`pure_tabu_match`、`pure_tabu_participant`、`pure_tabu_search_test`、`pure_thompson`、`pure_thompson_league`、`pure_thompson_test`、`pure_tree_test`

## 4. AI ごとの接続計画

AI ごとの照合、Engine 接続、participant 登録、固有 fixture、学習プロファイル、共通機能の起票案は、[全公式AIの接続計画](AI_CONNECTION_PLANS.md) を正本とします。本章にあった162行の表は、そのページに移しました。

## 5. 検査と関連

- 接続計画の表と学習プロファイルは、`tools/ai_connection_plans/` の試験で検査します。対局のソースは変えません。Engine・ParticipantRegistry の仕様を変える場合は、別 Issue で主担当が承認します。
- 関連: [AI 構築キューと並列担当の手順](AI_BUILD_QUEUE.md)、[欠落リストの一覧（先頭10体）](GAP_LISTS.md)、[名前なしReference AIの個別設計（#474〜#489）](PURE_REFERENCE_AI_DESIGN.md)、[手法単体AI（Tomiya pure）の構築キュー](PURE_TECHNIQUE_AI_QUEUE.md)、[第1次 Tomiya AI リーグ 参加者名簿](FIRST_LEAGUE_ROSTER.md)、[競技個体Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md)
