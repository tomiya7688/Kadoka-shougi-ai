# 全公式AIの実装接続仕様と設計欠落レビュー

- 目的: 全公式AI（名前付き103体、名前なし手法単体59体）を、既存の Engine・ParticipantRegistry・[AI 構築キュー](AI_BUILD_QUEUE.md) の契約に接続するための共通仕様と、設計欠落の一覧を示します。
- 状態: 下書き（全体未承認）
- 最終確認日: 2026-12-31

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。承認欄は空のままです。承認は主担当が行います。

## 要約

設計欠落は、共通の欠落が13件（K-01〜K-13）、名前付き103体の Issue 本文の照合結果（第4.1節）、手法単体59体の台帳照合（第4.3節）です。名前付き103体の Issue 本文は、本レビューですべて読みました。第4.1節の×は、10項目の記述が本文に無いことを、機械的なキーワード照合で示したものです。記述の内容が妥当かどうかは、まだ確認していません。各 AI の欠落の中身は、各 AI の担当が欠落リストを作る時に確定します。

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

| 番号   | 欠落                                                                                                                                                               | 対象                                                                | Issue                                                                                                      |
| ---- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------- |
| K-01 | 共通部分が未完了です。「リーグ対局の時間切れの修正」は作業中で、「駒損と玉の安全度のコマンド」は未着手です。全 AI のリーグ投入が、この2件に依存します。                                                                                   | 162件すべて                                                           | [AI 構築キュー](AI_BUILD_QUEUE.md) の共通部分。別 Issue は未起票                                                           |
| K-02 | 履歴が必要かどうかの欄がありません。`history_aware()` に対応する設計項目が無く、AI ごとの判定が決まっていません。                                                                                              | 162件すべて                                                           | [#498](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/498) 共通仕様2                                    |
| K-03 | 履歴を使えない場合の legacy overload の方針（偽の履歴を作らない）を、AI ごとに決める欄がありません。                                                                                                     | 履歴を使う AI                                                          | [#498](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/498) 共通仕様2                                    |
| K-04 | 評価値の校正と、固有の目的値の trace の共通仕様がありません。`SearchResult` を変えるには、共通の別 Issue が必要です。                                                                                        | 評価を持つ AI                                                          | [#498](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/498) 共通仕様1。別 Issue は未起票                       |
| K-05 | 予算の開始前に合法 fallback を確保する既存の共通関数の有無を、未確認です。                                                                                                                       | 全 AI                                                              | [#498](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/498) 共通仕様3（未確認）                               |
| K-06 | 学習の有無の欄がありません。学習プロファイルの対象かどうかが、AI ごとに決まっていません。                                                                                                                   | 162件すべて                                                           | [#498](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/498) 共通仕様4                                    |
| K-07 | 名前付きAIと名前なしAIの family token の対応表がありません。Registry の family を一覧で決める必要があります。                                                                                         | 162件すべて                                                           | [Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md)。別 Issue は未起票                                               |
| K-08 | 手法単体の件数が、文書間で一致していませんでした。目次（[README](../README.md)）は「86件、判断保留8件」と書いていましたが、台帳 [手法単体AI（Tomiya pure）の構築キュー](PURE_TECHNIQUE_AI_QUEUE.md) は59件です。目次を59件に修正しました（本作業で修正済み）。「判断保留8件」は台帳に根拠が無いため、目次から外しました。 | 名前なし59件 | [#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473) |
| K-09 | `PURE_REFERENCE_AI_DESIGN.md` の識別子20件が、59件の台帳にありません（名称の不一致、または個別の test・engine 名）。一覧は3.3節です。                                                                      | 手法単体                                                              | [#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473)、[#474〜#489](PURE_REFERENCE_AI_DESIGN.md) |
| K-10 | 名前なし59件のうち43件に、個別設計がありません。一覧は3.2節です。                                                                                                                             | 手法単体42件                                                           | [#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473)                                          |
| K-11 | 賢者メリースライム（[#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443)）の本文は、依存する AI を列挙しています（#305・#307・#308・#312・#313・#316・#319・#203・#216・#310・#397〜#404・#406・#416・#433・#435・#436・#439・#440・#441・#444・#445 など）。欠落は、(1) 依存先の実装状態が本文に無いこと、(2) 未実装の部品を使う時の扱い（代替・省略・停止）が無いこと、(3) 依存先の固有目的を、統合の中でどう保つかが決まっていないことです。 | [#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443) | [#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443) |
| K-12 | 参照されている [#493](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/493)（名前なし43候補の実装着手仕様・共通契約）と [#428](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/428)（Kadokaリーグ対戦から各AIを学習させる）は、題名だけ確認しました。本文は本レビューでは未照合です。 | #493・#428 | 未照合（題名のみ確認） |
| K-13 | 欠落リストが無いのは、名前付き93体（先頭10体以外）と手法単体59体です。名前付き103体の Issue 本文は、本レビューで読みました（第4.1節）。 | 152行 | 各 AI の Issue（[AI 構築キュー](AI_BUILD_QUEUE.md) の表を参照） |

### 3.2 手法単体（名前なし）で個別設計が無い43件（K-10）

| 識別子（台帳にある43件）                        |
| ------------------------------------ |
| `pure_actor_critic`                  |
| `pure_alpha_beta`                    |
| `pure_alphazero`                     |
| `pure_cfr`                           |
| `pure_continual_learning`            |
| `pure_decision_transformer`          |
| `pure_dqn`                           |
| `pure_episodic_memory`               |
| `pure_epsilon_greedy`                |
| `pure_evaluation`                    |
| `pure_expert_iteration`              |
| `pure_genetic_programming_evaluator` |
| `pure_information_gain_search`       |
| `pure_mcts_puct`                     |
| `pure_mcts_uct`                      |
| `pure_median_rank_random`            |
| `pure_median_score_random`           |
| `pure_meta_learning`                 |
| `pure_minimax`                       |
| `pure_muzero`                        |
| `pure_nnue`                          |
| `pure_novelty_search`                |
| `pure_policy`                        |
| `pure_policy_value`                  |
| `pure_ppo`                           |
| `pure_proof_number_search`           |
| `pure_q_learning`                    |
| `pure_quality_diversity`             |
| `pure_random_avoid`                  |
| `pure_random_branch_point`           |
| `pure_rank_sampling`                 |
| `pure_reinforce`                     |
| `pure_sarsa`                         |
| `pure_softmax_move_sampling`         |
| `pure_successor_features_gpi`        |
| `pure_supervised_policy`             |
| `pure_td_lambda`                     |
| `pure_topk_random`                   |
| `pure_trajectory_transformer`        |
| `pure_tree`                         |
| `pure_uncertainty_random`            |
| `pure_uniform_random`                |
| `pure_value`                         |

### 3.3 個別設計にあるが台帳に無い識別子（K-09、20件）

| 識別子                                |
| ---------------------------------- |
| `pure_annealing_engine`            |
| `pure_best_first`                  |
| `pure_best_first_core_test`        |
| `pure_best_first_match_test`       |
| `pure_best_first_search_test`      |
| `pure_flat_monte_carlo_league`     |
| `pure_flat_monte_carlo_match_test` |
| `pure_flat_monte_carlo_test`       |
| `pure_simulated_annealing_match`   |
| `pure_simulated_annealing_test`    |
| `pure_tabu_engine`                 |
| `pure_tabu_match`                  |
| `pure_tabu_participant`            |
| `pure_tabu_search_test`            |
| `pure_cma_es_test`                 |
| `pure_cma_es_training`              |
| `pure_thompson`                    |
| `pure_thompson_league`             |
| `pure_thompson_test`               |
| `pure_tree_test`                   |

## 4. AI 別の接続と欠落

本章は、名前付き103体の個別 Issue 本文の照合（4.1）、Engine 接続と participant 登録の計画（4.2）、手法単体59体の台帳照合（4.3）です。4.2 の「仕様不足」は、本文に無い仕様を推測で埋めず、欠落として記録したものです。承認は主担当が行います。

### 4.1 名前付きAIの Issue 本文照合（103体）

照合方法: 各 Issue 本文（`gh api` で読んだ body）に、10項目に対応する記述（キーワード）があるかを機械的に調べた一次判定です。○は記述がある、×は記述が無い（欠落）です。内容の妥当性は確認していません。名称一致は、Issue タイトルに AI 名があるかの判定です（△は名前の一部だけ一致）。未チェック完了条件は、本文の「- [ ]」の数です。×が1つ以上ある行は 3 行です。×の項目別の件数は、既存型 0、追加モジュール 0、依存 0、fixture 1、データ形式 0、予算停止 1、リーグ登録 0、学習有無 1、履歴 1、合法・終局 0 です。

注記: #57・#58 は湯のみコウモリの2 Issue をまとめて照合しました。#361 は Shougi man Lv1〜Lv4 の4体が1 Issue を共有し、Lv別の設計は未分割です。#443 は依存先を列挙しています（K-11）。

| 順 | AI | Issue | 名称一致 | 本文字数 | 未チェック完了条件 | 既存型 | 追加モジュール | 依存 | fixture | データ形式 | 予算停止 | リーグ登録 | 学習有無 | 履歴 | 合法・終局 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | かたいやつ | [#200](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/200) | ○ | 1283 | 10 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | × | ○ |
| 2 | 湯のみコウモリ | [#57](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/57) [#58](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/58) | ○ | 830 | 7 | ○ | ○ | ○ | × | ○ | × | ○ | ○ | ○ | ○ |
| 3 | つめるやつ | [#190](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/190) | ○ | 1645 | 3 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 4 | 願いの大樹 | [#197](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/197) | ○ | 5290 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 5 | 番犬ヌーヌー | [#202](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/202) | ○ | 6707 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 6 | おばけ まる | [#203](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/203) | ○ | 10370 | 22 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 7 | おばけ かどか | [#216](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/216) | ○ | 10974 | 25 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 8 | まだない世界 | [#301](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/301) | ○ | 2258 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 9 | 砂漠のおてんば姫 | [#304](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/304) | ○ | 2143 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 10 | 雪の村の死神ユキムラ | [#305](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/305) | ○ | 4986 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 11 | トラップネズミ | [#307](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/307) | ○ | 5809 | 16 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 12 | 真昼のほうき星 | [#308](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/308) | ○ | 5535 | 14 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 13 | 涙のハートゴーレム | [#309](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/309) | ○ | 6819 | 16 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 14 | トレーニングセンターのライムちゃん | [#310](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/310) | ○ | 6516 | 16 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 15 | エゴギターマシーン | [#312](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/312) | ○ | 6260 | 16 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 16 | だから僕は将棋をやめた | [#313](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/313) | ○ | 6673 | 16 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 17 | ピピ、ガガガ...ポカン | [#314](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/314) | ○ | 7600 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 18 | ヒトモドキ | [#315](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/315) | ○ | 8321 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 19 | 神意ゼミの劣等生 ユナ | [#316](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/316) | ○ | 9828 | 18 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 20 | タダシサノウタ | [#318](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/318) | ○ | 7216 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 21 | 不気味な種 | [#319](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/319) | ○ | 9324 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 22 | Doorsへようこそ | [#320](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/320) | ○ | 7844 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 23 | あなたはhejkrfikfですか？ | [#322](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/322) | ○ | 8574 | 19 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 24 | アリの巣 | [#324](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/324) | ○ | 9924 | 20 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 25 | 酒酔いアメーバ | [#325](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/325) | ○ | 6648 | 13 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 26 | 迷宮の入口 | [#326](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/326) | ○ | 10446 | 16 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 27 | 新幹線トビウオ | [#327](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/327) | ○ | 8244 | 15 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 28 | 愉快なヒーロー | [#330](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/330) | ○ | 4188 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 29 | 危ない筋肉 | [#331](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/331) | ○ | 4987 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 30 | 司法裁判所 | [#333](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/333) | ○ | 6114 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 31 | 探索者 | [#335](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/335) | ○ | 7671 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 32 | たつまき | [#337](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/337) | ○ | 5629 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 33 | 地下鉄言霊線 | [#338](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/338) | ○ | 6281 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 34 | 炭素呼吸 | [#339](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/339) | ○ | 7169 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 35 | 隣の席の秋沢愛菜 | [#340](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/340) | ○ | 5385 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 36 | 夕焼けガニ | [#341](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/341) | ○ | 7340 | 13 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 37 | フンコロガシ | [#342](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/342) | ○ | 8673 | 13 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 38 | 特急レモン号 | [#343](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/343) | ○ | 7107 | 15 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 39 | ゆっくりこっくりカタツムリ | [#344](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/344) | ○ | 7901 | 16 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 40 | リーグデータベースゴー | [#345](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/345) | ○ | 9711 | 18 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 41 | リーグデータベースインデックス | [#346](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/346) | ○ | 8391 | 16 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 42 | 今年は不作だなあ | [#347](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/347) | ○ | 8075 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 43 | ハイパーアルコール | [#348](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/348) | ○ | 7572 | 16 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 44 | 空中庭園ロールランド | [#349](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/349) | ○ | 9014 | 16 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 45 | 最後の生娘 | [#350](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/350) | ○ | 8654 | 18 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 46 | リーグデータベースマイナー | [#351](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/351) | ○ | 7171 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 47 | 猫の手 | [#353](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/353) | ○ | 6167 | 14 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 48 | 一揆千日 | [#356](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/356) | ○ | 8616 | 19 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 49 | 鳴 | [#357](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/357) | ○ | 6845 | 18 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 50 | ノットマイナス | [#358](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/358) | ○ | 7360 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 51 | ダイナミックマシン | [#359](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/359) | ○ | 7482 | 20 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 52 | スタティックマシン | [#360](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/360) | ○ | 8020 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 53 | Shougi man Lv1 | [#361](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/361) | ○ | 4558 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 54 | Shougi man Lv2 | [#361](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/361) | △ | 4558 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 55 | Shougi man Lv3 | [#361](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/361) | △ | 4558 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 56 | Shougi man Lv4 | [#361](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/361) | △ | 4558 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 57 | 音楽AI | [#362](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/362) | ○ | 5409 | 13 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 58 | シーソー | [#369](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/369) | ○ | 5413 | 13 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 59 | Gaka | [#370](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/370) | ○ | 6559 | 14 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 60 | 未来人 | [#371](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/371) | ○ | 6477 | 15 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 61 | 流砂の番人 | [#372](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/372) | ○ | 6488 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 62 | 若者よ、前だけ向いて歩け | [#374](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/374) | ○ | 6409 | 13 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 63 | 諸葛亮二世 | [#375](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/375) | ○ | 6387 | 14 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 64 | 逃げるは恥だが役に立つ | [#376](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/376) | ○ | 6477 | 14 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 65 | 大工の血税 | [#377](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/377) | ○ | 7262 | 14 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 66 | 運命の案内人 | [#387](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/387) | ○ | 8570 | 15 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 67 | 十字架のロザリオ | [#388](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/388) | ○ | 8392 | 16 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 68 | エッグラ銀行 | [#389](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/389) | ○ | 9350 | 19 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 69 | 震度レーダー | [#390](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/390) | ○ | 7469 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 70 | 命絆 | [#391](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/391) | ○ | 8706 | 21 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 71 | あの日見た灯火はもうここにはない | [#392](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/392) | ○ | 8104 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 72 | Who is your father？ | [#393](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/393) | ○ | 9469 | 19 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 73 | ボウケンシャA | [#394](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/394) | ○ | 10035 | 19 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 74 | メタルスライムのロム | [#395](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/395) | ○ | 7304 | 14 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 75 | 泉のクリスタルスライム | [#397](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/397) | ○ | 9609 | 21 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 76 | ウィードスライム | [#398](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/398) | ○ | 8171 | 16 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 77 | 山の上のプロペラスライム | [#399](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/399) | ○ | 7854 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 78 | リリカルスライム | [#400](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/400) | ○ | 5193 | 14 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 79 | おばけのゆゆる君 | [#401](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/401) | ○ | 7091 | 17 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 80 | 魔女ヒヒル | [#402](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/402) | ○ | 8025 | 15 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 81 | 熊のリン | [#403](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/403) | ○ | 3833 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 82 | 案山子のユキナ | [#404](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/404) | ○ | 4438 | 13 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 83 | ブザービーター | [#405](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/405) | ○ | 6737 | 12 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 84 | 図書委員のリンネ | [#406](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/406) | ○ | 10156 | 15 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 85 | 私だけの王子様 | [#410](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/410) | ○ | 5657 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 86 | 将棋打ちのJS | [#412](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/412) | ○ | 7844 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 87 | ちょっといい頭脳 | [#414](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/414) | ○ | 8996 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 88 | トレンド-マシン | [#415](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/415) | ○ | 7267 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 89 | 地底探索機 | [#416](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/416) | ○ | 9640 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 90 | どこか物憂げな少女 | [#418](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/418) | ○ | 10152 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 91 | 松本陽菜生徒会長 | [#419](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/419) | ○ | 9789 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 92 | 永遠に伸びるじゃがいもの芽 | [#433](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/433) | ○ | 3999 | 7 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 93 | 龍門の三姉妹 | [#435](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/435) | ○ | 2661 | 6 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 94 | 数学者エレメンダール | [#436](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/436) | ○ | 4382 | 6 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 95 | 桐川南 | [#439](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/439) | ○ | 2913 | 6 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 96 | 長老ピヨル | [#440](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/440) | ○ | 2861 | 6 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 97 | 誰かのメモ帳 | [#441](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/441) | ○ | 3387 | 6 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 98 | 誰も知らないせかい | [#444](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/444) | ○ | 2909 | 6 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 99 | 言霊の毒の沼 | [#445](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/445) | ○ | 2696 | 5 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 100 | 夜のおばけ なな | [#467](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/467) | ○ | 1515 | 4 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | × | ○ | ○ |
| 101 | 川のおばけ きらりちゃん | [#469](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/469) | ○ | 1660 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 102 | おばけのヒイラギ | [#470](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/470) | ○ | 1627 | 0 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| 162 | 賢者メリースライム | [#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443) | ○ | 4115 | 7 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |

### 4.2 Engine 接続と participant 登録の計画（103体）

「仕様不足」は、本文に無い仕様です。推測で埋めず、欠落として残しています。family の token と登録の7 field（kind・layer・model_id・model_version・search_config_hash・orchestrator_config_hash・time_control_config_hash）は、[Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md) の既存仕様に従って、AI ごとに確定させる必要があります。participant ID は、8 field（family を含む）からの sha256 で作るため、全 field が揃うまで確定しません。

| 順 | AI | Engine接続 | family | 登録の7 field | 既存の欠落リスト |
| --- | --- | --- | --- | --- | --- |
| 1 | かたいやつ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | gap_lists/katai.md（未承認） |
| 2 | 湯のみコウモリ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | gap_lists/yunomi-bat.md（未承認） |
| 3 | つめるやつ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | gap_lists/tsumeru.md（未承認） |
| 4 | 願いの大樹 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field のうち本文に記載: model_id（残りは仕様不足） | gap_lists/negai.md（未承認） |
| 5 | 番犬ヌーヌー | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | gap_lists/nunu.md（未承認） |
| 6 | おばけ まる | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | gap_lists/obake-maru.md（未承認） |
| 7 | おばけ かどか | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: kind、layer（残りは仕様不足） | gap_lists/obake-kadoka.md（未承認） |
| 8 | まだない世界 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | gap_lists/mada-nai.md（未承認） |
| 9 | 砂漠のおてんば姫 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | gap_lists/sabaku.md（未承認） |
| 10 | 雪の村の死神ユキムラ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | gap_lists/yuki.md（未承認） |
| 11 | トラップネズミ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 12 | 真昼のほうき星 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 13 | 涙のハートゴーレム | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 14 | トレーニングセンターのライムちゃん | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 15 | エゴギターマシーン | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 16 | だから僕は将棋をやめた | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 17 | ピピ、ガガガ...ポカン | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 18 | ヒトモドキ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 19 | 神意ゼミの劣等生 ユナ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 20 | タダシサノウタ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 21 | 不気味な種 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 22 | Doorsへようこそ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 23 | あなたはhejkrfikfですか？ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 24 | アリの巣 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 25 | 酒酔いアメーバ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 26 | 迷宮の入口 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 27 | 新幹線トビウオ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 28 | 愉快なヒーロー | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 29 | 危ない筋肉 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 30 | 司法裁判所 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 31 | 探索者 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 32 | たつまき | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 33 | 地下鉄言霊線 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 34 | 炭素呼吸 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 35 | 隣の席の秋沢愛菜 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 36 | 夕焼けガニ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 37 | フンコロガシ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 38 | 特急レモン号 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 39 | ゆっくりこっくりカタツムリ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 40 | リーグデータベースゴー | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 41 | リーグデータベースインデックス | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 42 | 今年は不作だなあ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 43 | ハイパーアルコール | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 44 | 空中庭園ロールランド | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 45 | 最後の生娘 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 46 | リーグデータベースマイナー | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 47 | 猫の手 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 48 | 一揆千日 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 49 | 鳴 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 50 | ノットマイナス | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 51 | ダイナミックマシン | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 52 | スタティックマシン | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 53 | Shougi man Lv1 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 54 | Shougi man Lv2 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 55 | Shougi man Lv3 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 56 | Shougi man Lv4 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 57 | 音楽AI | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 58 | シーソー | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 59 | Gaka | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 60 | 未来人 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 61 | 流砂の番人 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 62 | 若者よ、前だけ向いて歩け | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 63 | 諸葛亮二世 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 64 | 逃げるは恥だが役に立つ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 65 | 大工の血税 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 66 | 運命の案内人 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 67 | 十字架のロザリオ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 68 | エッグラ銀行 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 69 | 震度レーダー | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 70 | 命絆 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 71 | あの日見た灯火はもうここにはない | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 72 | Who is your father？ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 73 | ボウケンシャA | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: model_version（残りは仕様不足） | 未作成 |
| 74 | メタルスライムのロム | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 75 | 泉のクリスタルスライム | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 76 | ウィードスライム | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 77 | 山の上のプロペラスライム | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field のうち本文に記載: kind（残りは仕様不足） | 未作成 |
| 78 | リリカルスライム | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 79 | おばけのゆゆる君 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 80 | 魔女ヒヒル | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 81 | 熊のリン | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 82 | 案山子のユキナ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 83 | ブザービーター | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 84 | 図書委員のリンネ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 85 | 私だけの王子様 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 86 | 将棋打ちのJS | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 87 | ちょっといい頭脳 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語なし（既定案のみ・仕様不足） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 88 | トレンド-マシン | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: model_version（残りは仕様不足） | 未作成 |
| 89 | 地底探索機 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field のうち本文に記載: layer（残りは仕様不足） | 未作成 |
| 90 | どこか物憂げな少女 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 本文に family の記述あり。token は未確定（仕様不足・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 91 | 松本陽菜生徒会長 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 92 | 永遠に伸びるじゃがいもの芽 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 93 | 龍門の三姉妹 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 94 | 数学者エレメンダール | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 95 | 桐川南 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 96 | 長老ピヨル | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 97 | 誰かのメモ帳 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 98 | 誰も知らないせかい | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 99 | 言霊の毒の沼 | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 100 | 夜のおばけ なな | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 101 | 川のおばけ きらりちゃん | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 102 | おばけのヒイラギ | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |
| 162 | 賢者メリースライム | 既定案: 既存Engine派生か外部adapter（未選定）。Engine の語あり（派生名・adapter 名は要確定） | 仕様不足（family 未記載・K-07） | 7 field とも未記載（仕様不足） | 未作成 |

### 4.3 手法単体（名前なし59件）の台帳照合

台帳の59件（[PURE_TECHNIQUE_AI_QUEUE.md](PURE_TECHNIQUE_AI_QUEUE.md)）と、個別設計の有無を照合した結果です。個別設計は [PURE_REFERENCE_AI_DESIGN.md](PURE_REFERENCE_AI_DESIGN.md)（#474〜#489）の16件です。3.2節と3.3節の件数は、この照合から作っています。

| 順   | AI                                      | 種別   | 参照Issue | 接続の既定案                                                             | 設計欠落                                              |
| --- | --------------------------------------- | ---- | ------- | ------------------------------------------------------------------ | ------------------------------------------------- |
| 103 | Tomiya continual learning AI            | 手法単体 | #473 台帳 | family候補 `pure_continual_learning`。Engine派生を基本案とする（未承認）            | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 104 | Tomiya decision transformer AI          | 手法単体 | #473 台帳 | family候補 `pure_decision_transformer`。Engine派生を基本案とする（未承認）          | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 105 | Tomiya trajectory transformer AI        | 手法単体 | #473 台帳 | family候補 `pure_trajectory_transformer`。Engine派生を基本案とする（未承認）        | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 106 | Tomiya episodic memory AI               | 手法単体 | #473 台帳 | family候補 `pure_episodic_memory`。Engine派生を基本案とする（未承認）               | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 107 | Tomiya information gain search AI       | 手法単体 | #473 台帳 | family候補 `pure_information_gain_search`。Engine派生を基本案とする（未承認）       | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 108 | Tomiya meta learning AI                 | 手法単体 | #473 台帳 | family候補 `pure_meta_learning`。Engine派生を基本案とする（未承認）                 | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 109 | Tomiya novelty search AI                | 手法単体 | #473 台帳 | family候補 `pure_novelty_search`。Engine派生を基本案とする（未承認）                | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 110 | Tomiya quality diversity AI             | 手法単体 | #473 台帳 | family候補 `pure_quality_diversity`。Engine派生を基本案とする（未承認）             | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 111 | Tomiya successor features gpi AI        | 手法単体 | #473 台帳 | family候補 `pure_successor_features_gpi`。Engine派生を基本案とする（未承認）        | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 112 | Tomiya uniform random AI                | 手法単体 | #473 台帳 | family候補 `pure_uniform_random`。Engine派生を基本案とする（未承認）                | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 113 | Tomiya softmax move sampling AI         | 手法単体 | #473 台帳 | family候補 `pure_softmax_move_sampling`。Engine派生を基本案とする（未承認）         | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 114 | Tomiya epsilon greedy AI                | 手法単体 | #473 台帳 | family候補 `pure_epsilon_greedy`。Engine派生を基本案とする（未承認）                | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 115 | Tomiya genetic programming evaluator AI | 手法単体 | #473 台帳 | family候補 `pure_genetic_programming_evaluator`。Engine派生を基本案とする（未承認） | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 116 | Tomiya minimax AI                       | 手法単体 | #473 台帳 | family候補 `pure_minimax`。Engine派生を基本案とする（未承認）                       | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 117 | Tomiya alpha beta AI                    | 手法単体 | #473 台帳 | family候補 `pure_alpha_beta`。Engine派生を基本案とする（未承認）                    | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 118 | Tomiya mcts uct AI                      | 手法単体 | #473 台帳 | family候補 `pure_mcts_uct`。Engine派生を基本案とする（未承認）                      | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 119 | Tomiya mcts puct AI                     | 手法単体 | #473 台帳 | family候補 `pure_mcts_puct`。Engine派生を基本案とする（未承認）                     | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 120 | Tomiya proof number search AI           | 手法単体 | #473 台帳 | family候補 `pure_proof_number_search`。Engine派生を基本案とする（未承認）           | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 121 | Tomiya evaluation AI                    | 手法単体 | #473 台帳 | family候補 `pure_evaluation`。Engine派生を基本案とする（未承認）                    | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 122 | Tomiya policy AI                        | 手法単体 | #473 台帳 | family候補 `pure_policy`。Engine派生を基本案とする（未承認）                        | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 123 | Tomiya value AI                         | 手法単体 | #473 台帳 | family候補 `pure_value`。Engine派生を基本案とする（未承認）                         | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 124 | Tomiya policy value AI                  | 手法単体 | #473 台帳 | family候補 `pure_policy_value`。Engine派生を基本案とする（未承認）                  | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 125 | Tomiya tree AI                          | 手法単体 | #473 台帳 | family候補 `pure_tree`。Engine派生を基本案とする（未承認）                          | 個別設計無し（台帳のみ。tools/pure_tree は永続木の構造で AI の設計ではない）。欠落リストは未作成  |
| 126 | Tomiya random avoid AI                  | 手法単体 | #473 台帳 | family候補 `pure_random_avoid`。Engine派生を基本案とする（未承認）                  | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 127 | Tomiya td lambda AI                     | 手法単体 | #473 台帳 | family候補 `pure_td_lambda`。Engine派生を基本案とする（未承認）                     | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 128 | Tomiya q learning AI                    | 手法単体 | #473 台帳 | family候補 `pure_q_learning`。Engine派生を基本案とする（未承認）                    | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 129 | Tomiya sarsa AI                         | 手法単体 | #473 台帳 | family候補 `pure_sarsa`。Engine派生を基本案とする（未承認）                         | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 130 | Tomiya dqn AI                           | 手法単体 | #473 台帳 | family候補 `pure_dqn`。Engine派生を基本案とする（未承認）                           | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 131 | Tomiya reinforce AI                     | 手法単体 | #473 台帳 | family候補 `pure_reinforce`。Engine派生を基本案とする（未承認）                     | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 132 | Tomiya actor critic AI                  | 手法単体 | #473 台帳 | family候補 `pure_actor_critic`。Engine派生を基本案とする（未承認）                  | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 133 | Tomiya ppo AI                           | 手法単体 | #473 台帳 | family候補 `pure_ppo`。Engine派生を基本案とする（未承認）                           | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 134 | Tomiya supervised policy AI             | 手法単体 | #473 台帳 | family候補 `pure_supervised_policy`。Engine派生を基本案とする（未承認）             | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 135 | Tomiya cfr AI                           | 手法単体 | #473 台帳 | family候補 `pure_cfr`。Engine派生を基本案とする（未承認）                           | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 136 | Tomiya muzero AI                        | 手法単体 | #473 台帳 | family候補 `pure_muzero`。Engine派生を基本案とする（未承認）                        | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 137 | Tomiya alphazero AI                     | 手法単体 | #473 台帳 | family候補 `pure_alphazero`。Engine派生を基本案とする（未承認）                     | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 138 | Tomiya expert iteration AI              | 手法単体 | #473 台帳 | family候補 `pure_expert_iteration`。Engine派生を基本案とする（未承認）              | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 139 | Tomiya nnue AI                          | 手法単体 | #473 台帳 | family候補 `pure_nnue`。Engine派生を基本案とする（未承認）                          | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 140 | Tomiya median rank random AI            | 手法単体 | #473 台帳 | family候補 `pure_median_rank_random`。Engine派生を基本案とする（未承認）            | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 141 | Tomiya median score random AI           | 手法単体 | #473 台帳 | family候補 `pure_median_score_random`。Engine派生を基本案とする（未承認）           | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 142 | Tomiya topk random AI                   | 手法単体 | #473 台帳 | family候補 `pure_topk_random`。Engine派生を基本案とする（未承認）                   | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 143 | Tomiya rank sampling AI                 | 手法単体 | #473 台帳 | family候補 `pure_rank_sampling`。Engine派生を基本案とする（未承認）                 | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 144 | Tomiya uncertainty random AI            | 手法単体 | #473 台帳 | family候補 `pure_uncertainty_random`。Engine派生を基本案とする（未承認）            | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 145 | Tomiya random branch point AI           | 手法単体 | #473 台帳 | family候補 `pure_random_branch_point`。Engine派生を基本案とする（未承認）           | 個別設計無し（台帳のみ）。欠落リストは未作成                            |
| 146 | Tomiya beam search AI                   | 手法単体 | #473 台帳 | family候補 `pure_beam_search`。Engine派生を基本案とする（未承認）                   | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 147 | Tomiya flat monte carlo AI              | 手法単体 | #473 台帳 | family候補 `pure_flat_monte_carlo`。Engine派生を基本案とする（未承認）              | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 148 | Tomiya decision tree AI                 | 手法単体 | #473 台帳 | family候補 `pure_decision_tree`。Engine派生を基本案とする（未承認）                 | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 149 | Tomiya random forest AI                 | 手法単体 | #473 台帳 | family候補 `pure_random_forest`。Engine派生を基本案とする（未承認）                 | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 150 | Tomiya gradient boosting AI             | 手法単体 | #473 台帳 | family候補 `pure_gradient_boosting`。Engine派生を基本案とする（未承認）             | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 151 | Tomiya svm AI                           | 手法単体 | #473 台帳 | family候補 `pure_svm`。Engine派生を基本案とする（未承認）                           | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 152 | Tomiya knn AI                           | 手法単体 | #473 台帳 | family候補 `pure_knn`。Engine派生を基本案とする（未承認）                           | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 153 | Tomiya naive bayes AI                   | 手法単体 | #473 台帳 | family候補 `pure_naive_bayes`。Engine派生を基本案とする（未承認）                   | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 154 | Tomiya best first search AI             | 手法単体 | #473 台帳 | family候補 `pure_best_first_search`。Engine派生を基本案とする（未承認）             | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 155 | Tomiya ssstar AI                        | 手法単体 | #473 台帳 | family候補 `pure_ssstar`。Engine派生を基本案とする（未承認）                        | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 156 | Tomiya simulated annealing AI           | 手法単体 | #473 台帳 | family候補 `pure_simulated_annealing`。Engine派生を基本案とする（未承認）           | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 157 | Tomiya tabu search AI                   | 手法単体 | #473 台帳 | family候補 `pure_tabu_search`。Engine派生を基本案とする（未承認）                   | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 158 | Tomiya cma es AI                        | 手法単体 | #473 台帳 | family候補 `pure_cma_es`。Engine派生を基本案とする（未承認）                        | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 159 | Tomiya cross entropy method AI          | 手法単体 | #473 台帳 | family候補 `pure_cross_entropy_method`。Engine派生を基本案とする（未承認）          | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 160 | Tomiya thompson sampling AI             | 手法単体 | #473 台帳 | family候補 `pure_thompson_sampling`。Engine派生を基本案とする（未承認）             | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |
| 161 | Tomiya exp3 AI                          | 手法単体 | #473 台帳 | family候補 `pure_exp3`。Engine派生を基本案とする（未承認）                          | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落リストは未作成  |

## 5. 共通の不足機能（別 Issue 候補）

以下は既存コードや設計で不足する共通機能です。Issue は起票していません（gh の書き込みは行っていません）。起票は主担当が承認してから行います。

1. 評価値の校正と、固有の目的値の trace の共通仕様（K-04）。対象は評価を持つ AI 全体です。
2. 履歴が必要かどうかの欄と、legacy overload の方針（K-02・K-03）。
3. 予算の開始前に合法 fallback を確保する既存の共通関数の有無（K-05、未確認）。
4. family token の対応表（名前付き・名前なしの全 AI）と、ID の規則（K-07）。
5. 学習プロファイルと採用 gate の AI 別定義（K-06）。既存基盤は `tools/league_learning/learning_profile.py`、`adoption_gate.py` です。
6. 依存部品が未実装の時の扱い（代替・省略・停止）の共通規則（K-11、[#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443)）。
7. リーグ投入の前提となる、共通部分の未完了（K-01）。

## 6. 検査と関連

- 本ページは文書だけを変えます。ソースは変えません。Engine・ParticipantRegistry の仕様を変える場合は、別 Issue で主担当が承認します。
- 関連: [AI 構築キューと並列担当の手順](AI_BUILD_QUEUE.md)、[欠落リストの一覧（先頭10体）](GAP_LISTS.md)、[名前なしReference AIの個別設計（#474〜#489）](PURE_REFERENCE_AI_DESIGN.md)、[手法単体AI（Tomiya pure）の構築キュー](PURE_TECHNIQUE_AI_QUEUE.md)、[第1次 Tomiya AI リーグ 参加者名簿](FIRST_LEAGUE_ROSTER.md)、[競技個体Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md)
