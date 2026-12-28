# 全公式AIの実装接続仕様と設計欠落レビュー

- 目的: 全公式AI（名前付き103体、名前なし手法単体59体）を、既存の Engine・ParticipantRegistry・[AI 構築キュー](AI_BUILD_QUEUE.md) の契約に接続するための共通仕様と、設計欠落の一覧を示します。
- 状態: 下書き（全体未承認）
- 最終確認日: 2026-12-28

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。承認欄は空のままです。承認は主担当が行います。

## 要約

全 AI の接続仕様は、既存の `kadoka::shogi::Engine`、`ParticipantRegistry`、AI 構築キューの規則に従います。新しい共通契約は作りません。本ページは、その規則を全 AI に当てはめた場合の共通部分（第2章）と、設計欠落（第3章）を一覧にします。

設計欠落は、共通の欠落が13件（K-01〜K-13）、AI ごとの欠落が162行です。AI ごとの欠落のうち、欠落リストがあるのは先頭10体だけで、残りは欠落リストが未作成です。本レビューでは、名前付きAIの Issue 本文を個別には読んでいません。そのため、各 AI の欠落の中身は未確認のままです。中身は、各 AI の担当が欠落リストを作る時に確定します。

「未確認」は、設計書や Issue 本文を読めなかったものです。実装の有無ではありません。

AI ごとの接続計画と欠落表（162行）は、[全公式AIの接続計画](AI_CONNECTION_PLAN.md) にあります。第3章と第4章は作成前の調査の記録です。解消の状況は3.4節に示します。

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
| K-08 | 手法単体の件数が、文書間で一致していません。`PURE_TECHNIQUE_AI_QUEUE.md` は59件です。[目次](../README.md) は「86件、判断保留8件」と書いています。                                                               | 名前なし59件                                                           | [#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473)                                          |
| K-09 | `PURE_REFERENCE_AI_DESIGN.md` の識別子18件が、59件の台帳にありません（名称の不一致、または個別の test・engine 名）。一覧は3.3節です。                                                                      | 手法単体                                                              | [#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473)、[#474〜#489](PURE_REFERENCE_AI_DESIGN.md) |
| K-10 | 名前なし59件のうち42件に、個別設計がありません。一覧は3.2節です。                                                                                                                             | 手法単体42件                                                           | [#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473)                                          |
| K-11 | 賢者メリースライムが依存する他 AI の部品が、設計に書かれていません。                                                                                                                             | [#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443) | [#443](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/443)                                          |
| K-12 | 参照されている [#493](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/493) と [#428](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/428) の本文を、本レビューでは未確認です。 | #493・#428                                                         | 未確認                                                                                                        |
| K-13 | 先頭10体以外の152行（名前付き93体、手法単体59体）には欠落リストがありません。名前付きAIの Issue 本文は本レビューでは未照合です。                                                                                        | 152行                                                              | 各 AI の Issue（[AI 構築キュー](AI_BUILD_QUEUE.md) の表を参照）                                                          |

### 3.2 手法単体（名前なし）で個別設計が無い42件（K-10）

| 識別子（台帳にある42件）                        |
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
| `pure_uncertainty_random`            |
| `pure_uniform_random`                |
| `pure_value`                         |

### 3.3 個別設計にあるが台帳に無い識別子（K-09、18件）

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
| `pure_thompson`                    |
| `pure_thompson_league`             |
| `pure_thompson_test`               |
| `pure_tree_test`                   |

### 3.4 解消の状況

| 番号                  | 状況                                                     |
| ------------------- | ------------------------------------------------------ |
| K-01                | 未解消です。[AI 構築キュー](AI_BUILD_QUEUE.md) の共通部分で扱います。        |
| K-02・K-03・K-06・K-07 | [接続計画](AI_CONNECTION_PLAN.md) で AI ごとの値と方針を定めました（未承認）。 |
| K-04・K-05           | 方針を定めました。共通部品は分離案 A・C で、起票前です。                         |
| K-08・K-09・K-10      | 解消しました。目次の件数を59件に直し、43候補の個別設計を照合しました。                  |
| K-11                | 依存列に部品の Issue を書きました。接続は未接続です。                         |
| K-13                | 全162行の欠落表を作りました。名前付き AI の完了条件ごとの照合は未完了です。              |

## 4. AI 別の接続と欠落

接続の既定案は、AI の種別から決めた案です。未選定の AI は、各 AI の担当が欠落リストで確定します。「未確認」は、Issue 本文や設計書を本レビューで読めなかったものです。

| 順   | AI                                      | 種別   | 参照Issue | 接続の既定案                                                             | 設計欠落                                              |
| --- | --------------------------------------- | ---- | ------- | ------------------------------------------------------------------ | ------------------------------------------------- |
| 1   | かたいやつ                                   | 名前付き | #200    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落リストあり: 未確認4件・未実装20件（gap_lists/katai.md）         |
| 2   | 湯のみコウモリ                                 | 名前付き | #57・#58 | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落リストあり: 未確認5件・未実装8件（gap_lists/yunomi-bat.md）     |
| 3   | つめるやつ                                   | 名前付き | #190    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落リストあり: 未確認13件・未実装14件（gap_lists/tsumeru.md）      |
| 4   | 願いの大樹                                   | 名前付き | #197    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落リストあり: 未確認7件・未実装17件（gap_lists/negai.md）         |
| 5   | 番犬ヌーヌー                                  | 名前付き | #202    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落リストあり: 未確認7件・未実装21件（gap_lists/nunu.md）          |
| 6   | おばけ まる                                  | 名前付き | #203    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落リストあり: 未確認23件・未実装26件（gap_lists/obake-maru.md）   |
| 7   | おばけ かどか                                 | 名前付き | #216    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落リストあり: 未確認11件・未実装53件（gap_lists/obake-kadoka.md） |
| 8   | まだない世界                                  | 名前付き | #301    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落リストあり: 未確認5件・未実装11件（gap_lists/mada-nai.md）      |
| 9   | 砂漠のおてんば姫                                | 名前付き | #304    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落リストあり: 未確認8件・未実装7件（gap_lists/sabaku.md）         |
| 10  | 雪の村の死神ユキムラ                              | 名前付き | #305    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落リストあり: 未確認4件・未実装21件（gap_lists/yuki.md）          |
| 11  | トラップネズミ                                 | 名前付き | #307    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 12  | 真昼のほうき星                                 | 名前付き | #308    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 13  | 涙のハートゴーレム                               | 名前付き | #309    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 14  | トレーニングセンターのライムちゃん                       | 名前付き | #310    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 15  | エゴギターマシーン                               | 名前付き | #312    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 16  | だから僕は将棋をやめた                             | 名前付き | #313    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 17  | ピピ、ガガガ...ポカン                            | 名前付き | #314    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 18  | ヒトモドキ                                   | 名前付き | #315    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 19  | 神意ゼミの劣等生 ユナ                             | 名前付き | #316    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 20  | タダシサノウタ                                 | 名前付き | #318    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 21  | 不気味な種                                   | 名前付き | #319    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 22  | Doorsへようこそ                              | 名前付き | #320    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 23  | あなたはhejkrfikfですか？                       | 名前付き | #322    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 24  | アリの巣                                    | 名前付き | #324    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 25  | 酒酔いアメーバ                                 | 名前付き | #325    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 26  | 迷宮の入口                                   | 名前付き | #326    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 27  | 新幹線トビウオ                                 | 名前付き | #327    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 28  | 愉快なヒーロー                                 | 名前付き | #330    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 29  | 危ない筋肉                                   | 名前付き | #331    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 30  | 司法裁判所                                   | 名前付き | #333    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 31  | 探索者                                     | 名前付き | #335    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 32  | たつまき                                    | 名前付き | #337    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 33  | 地下鉄言霊線                                  | 名前付き | #338    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 34  | 炭素呼吸                                    | 名前付き | #339    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 35  | 隣の席の秋沢愛菜                                | 名前付き | #340    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 36  | 夕焼けガニ                                   | 名前付き | #341    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 37  | フンコロガシ                                  | 名前付き | #342    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 38  | 特急レモン号                                  | 名前付き | #343    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 39  | ゆっくりこっくりカタツムリ                           | 名前付き | #344    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 40  | リーグデータベースゴー                             | 名前付き | #345    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 41  | リーグデータベースインデックス                         | 名前付き | #346    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 42  | 今年は不作だなあ                                | 名前付き | #347    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 43  | ハイパーアルコール                               | 名前付き | #348    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 44  | 空中庭園ロールランド                              | 名前付き | #349    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 45  | 最後の生娘                                   | 名前付き | #350    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 46  | リーグデータベースマイナー                           | 名前付き | #351    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 47  | 猫の手                                     | 名前付き | #353    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 48  | 一揆千日                                    | 名前付き | #356    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 49  | 鳴                                       | 名前付き | #357    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 50  | ノットマイナス                                 | 名前付き | #358    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 51  | ダイナミックマシン                               | 名前付き | #359    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 52  | スタティックマシン                               | 名前付き | #360    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 53  | Shougi man Lv1                          | 名前付き | #361    | 既存Engine派生か外部adapterを選定（未選定）                                       | #361 内のLv別設計が未分割。欠落リスト未作成                         |
| 54  | Shougi man Lv2                          | 名前付き | #361    | 既存Engine派生か外部adapterを選定（未選定）                                       | #361 内のLv別設計が未分割。欠落リスト未作成                         |
| 55  | Shougi man Lv3                          | 名前付き | #361    | 既存Engine派生か外部adapterを選定（未選定）                                       | #361 内のLv別設計が未分割。欠落リスト未作成                         |
| 56  | Shougi man Lv4                          | 名前付き | #361    | 既存Engine派生か外部adapterを選定（未選定）                                       | #361 内のLv別設計が未分割。欠落リスト未作成                         |
| 57  | 音楽AI                                    | 名前付き | #362    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 58  | シーソー                                    | 名前付き | #369    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 59  | Gaka                                    | 名前付き | #370    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 60  | 未来人                                     | 名前付き | #371    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 61  | 流砂の番人                                   | 名前付き | #372    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 62  | 若者よ、前だけ向いて歩け                            | 名前付き | #374    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 63  | 諸葛亮二世                                   | 名前付き | #375    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 64  | 逃げるは恥だが役に立つ                             | 名前付き | #376    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 65  | 大工の血税                                   | 名前付き | #377    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 66  | 運命の案内人                                  | 名前付き | #387    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 67  | 十字架のロザリオ                                | 名前付き | #388    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 68  | エッグラ銀行                                  | 名前付き | #389    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 69  | 震度レーダー                                  | 名前付き | #390    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 70  | 命絆                                      | 名前付き | #391    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 71  | あの日見た灯火はもうここにはない                        | 名前付き | #392    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 72  | Who is your father？                     | 名前付き | #393    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 73  | ボウケンシャA                                 | 名前付き | #394    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 74  | メタルスライムのロム                              | 名前付き | #395    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 75  | 泉のクリスタルスライム                             | 名前付き | #397    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 76  | ウィードスライム                                | 名前付き | #398    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 77  | 山の上のプロペラスライム                            | 名前付き | #399    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 78  | リリカルスライム                                | 名前付き | #400    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 79  | おばけのゆゆる君                                | 名前付き | #401    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 80  | 魔女ヒヒル                                   | 名前付き | #402    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 81  | 熊のリン                                    | 名前付き | #403    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 82  | 案山子のユキナ                                 | 名前付き | #404    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 83  | ブザービーター                                 | 名前付き | #405    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 84  | 図書委員のリンネ                                | 名前付き | #406    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 85  | 私だけの王子様                                 | 名前付き | #410    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 86  | 将棋打ちのJS                                 | 名前付き | #412    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 87  | ちょっといい頭脳                                | 名前付き | #414    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 88  | トレンド-マシン                                | 名前付き | #415    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 89  | 地底探索機                                   | 名前付き | #416    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 90  | どこか物憂げな少女                               | 名前付き | #418    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 91  | 松本陽菜生徒会長                                | 名前付き | #419    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 92  | 永遠に伸びるじゃがいもの芽                           | 名前付き | #433    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 93  | 龍門の三姉妹                                  | 名前付き | #435    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 94  | 数学者エレメンダール                              | 名前付き | #436    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 95  | 桐川南                                     | 名前付き | #439    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 96  | 長老ピヨル                                   | 名前付き | #440    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 97  | 誰かのメモ帳                                  | 名前付き | #441    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 98  | 誰も知らないせかい                               | 名前付き | #444    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 99  | 言霊の毒の沼                                  | 名前付き | #445    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 100 | 夜のおばけ なな                                | 名前付き | #467    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 101 | 川のおばけ きらりちゃん                            | 名前付き | #469    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 102 | おばけのヒイラギ                                | 名前付き | #470    | 既存Engine派生か外部adapterを選定（未選定）                                       | 欠落表は接続計画（完了条件ごとの照合は未完了）                           |
| 103 | Tomiya continual learning AI            | 手法単体 | #473 台帳 | family候補 `pure_continual_learning`。Engine派生を基本案とする（未承認）            | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 104 | Tomiya decision transformer AI          | 手法単体 | #473 台帳 | family候補 `pure_decision_transformer`。Engine派生を基本案とする（未承認）          | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 105 | Tomiya trajectory transformer AI        | 手法単体 | #473 台帳 | family候補 `pure_trajectory_transformer`。Engine派生を基本案とする（未承認）        | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 106 | Tomiya episodic memory AI               | 手法単体 | #473 台帳 | family候補 `pure_episodic_memory`。Engine派生を基本案とする（未承認）               | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 107 | Tomiya information gain search AI       | 手法単体 | #473 台帳 | family候補 `pure_information_gain_search`。Engine派生を基本案とする（未承認）       | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 108 | Tomiya meta learning AI                 | 手法単体 | #473 台帳 | family候補 `pure_meta_learning`。Engine派生を基本案とする（未承認）                 | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 109 | Tomiya novelty search AI                | 手法単体 | #473 台帳 | family候補 `pure_novelty_search`。Engine派生を基本案とする（未承認）                | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 110 | Tomiya quality diversity AI             | 手法単体 | #473 台帳 | family候補 `pure_quality_diversity`。Engine派生を基本案とする（未承認）             | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 111 | Tomiya successor features gpi AI        | 手法単体 | #473 台帳 | family候補 `pure_successor_features_gpi`。Engine派生を基本案とする（未承認）        | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 112 | Tomiya uniform random AI                | 手法単体 | #473 台帳 | family候補 `pure_uniform_random`。Engine派生を基本案とする（未承認）                | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 113 | Tomiya softmax move sampling AI         | 手法単体 | #473 台帳 | family候補 `pure_softmax_move_sampling`。Engine派生を基本案とする（未承認）         | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 114 | Tomiya epsilon greedy AI                | 手法単体 | #473 台帳 | family候補 `pure_epsilon_greedy`。Engine派生を基本案とする（未承認）                | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 115 | Tomiya genetic programming evaluator AI | 手法単体 | #473 台帳 | family候補 `pure_genetic_programming_evaluator`。Engine派生を基本案とする（未承認） | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 116 | Tomiya minimax AI                       | 手法単体 | #473 台帳 | family候補 `pure_minimax`。Engine派生を基本案とする（未承認）                       | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 117 | Tomiya alpha beta AI                    | 手法単体 | #473 台帳 | family候補 `pure_alpha_beta`。Engine派生を基本案とする（未承認）                    | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 118 | Tomiya mcts uct AI                      | 手法単体 | #473 台帳 | family候補 `pure_mcts_uct`。Engine派生を基本案とする（未承認）                      | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 119 | Tomiya mcts puct AI                     | 手法単体 | #473 台帳 | family候補 `pure_mcts_puct`。Engine派生を基本案とする（未承認）                     | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 120 | Tomiya proof number search AI           | 手法単体 | #473 台帳 | family候補 `pure_proof_number_search`。Engine派生を基本案とする（未承認）           | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 121 | Tomiya evaluation AI                    | 手法単体 | #473 台帳 | family候補 `pure_evaluation`。Engine派生を基本案とする（未承認）                    | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 122 | Tomiya policy AI                        | 手法単体 | #473 台帳 | family候補 `pure_policy`。Engine派生を基本案とする（未承認）                        | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 123 | Tomiya value AI                         | 手法単体 | #473 台帳 | family候補 `pure_value`。Engine派生を基本案とする（未承認）                         | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 124 | Tomiya policy value AI                  | 手法単体 | #473 台帳 | family候補 `pure_policy_value`。Engine派生を基本案とする（未承認）                  | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 125 | Tomiya tree AI                          | 手法単体 | #473 台帳 | family候補 `pure_tree`。Engine派生を基本案とする（未承認）                          | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 126 | Tomiya random avoid AI                  | 手法単体 | #473 台帳 | family候補 `pure_random_avoid`。Engine派生を基本案とする（未承認）                  | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 127 | Tomiya td lambda AI                     | 手法単体 | #473 台帳 | family候補 `pure_td_lambda`。Engine派生を基本案とする（未承認）                     | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 128 | Tomiya q learning AI                    | 手法単体 | #473 台帳 | family候補 `pure_q_learning`。Engine派生を基本案とする（未承認）                    | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 129 | Tomiya sarsa AI                         | 手法単体 | #473 台帳 | family候補 `pure_sarsa`。Engine派生を基本案とする（未承認）                         | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 130 | Tomiya dqn AI                           | 手法単体 | #473 台帳 | family候補 `pure_dqn`。Engine派生を基本案とする（未承認）                           | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 131 | Tomiya reinforce AI                     | 手法単体 | #473 台帳 | family候補 `pure_reinforce`。Engine派生を基本案とする（未承認）                     | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 132 | Tomiya actor critic AI                  | 手法単体 | #473 台帳 | family候補 `pure_actor_critic`。Engine派生を基本案とする（未承認）                  | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 133 | Tomiya ppo AI                           | 手法単体 | #473 台帳 | family候補 `pure_ppo`。Engine派生を基本案とする（未承認）                           | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 134 | Tomiya supervised policy AI             | 手法単体 | #473 台帳 | family候補 `pure_supervised_policy`。Engine派生を基本案とする（未承認）             | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 135 | Tomiya cfr AI                           | 手法単体 | #473 台帳 | family候補 `pure_cfr`。Engine派生を基本案とする（未承認）                           | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 136 | Tomiya muzero AI                        | 手法単体 | #473 台帳 | family候補 `pure_muzero`。Engine派生を基本案とする（未承認）                        | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 137 | Tomiya alphazero AI                     | 手法単体 | #473 台帳 | family候補 `pure_alphazero`。Engine派生を基本案とする（未承認）                     | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 138 | Tomiya expert iteration AI              | 手法単体 | #473 台帳 | family候補 `pure_expert_iteration`。Engine派生を基本案とする（未承認）              | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 139 | Tomiya nnue AI                          | 手法単体 | #473 台帳 | family候補 `pure_nnue`。Engine派生を基本案とする（未承認）                          | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 140 | Tomiya median rank random AI            | 手法単体 | #473 台帳 | family候補 `pure_median_rank_random`。Engine派生を基本案とする（未承認）            | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 141 | Tomiya median score random AI           | 手法単体 | #473 台帳 | family候補 `pure_median_score_random`。Engine派生を基本案とする（未承認）           | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 142 | Tomiya topk random AI                   | 手法単体 | #473 台帳 | family候補 `pure_topk_random`。Engine派生を基本案とする（未承認）                   | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 143 | Tomiya rank sampling AI                 | 手法単体 | #473 台帳 | family候補 `pure_rank_sampling`。Engine派生を基本案とする（未承認）                 | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 144 | Tomiya uncertainty random AI            | 手法単体 | #473 台帳 | family候補 `pure_uncertainty_random`。Engine派生を基本案とする（未承認）            | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 145 | Tomiya random branch point AI           | 手法単体 | #473 台帳 | family候補 `pure_random_branch_point`。Engine派生を基本案とする（未承認）           | 個別設計有（PURE_43_CANDIDATE_SPEC.md、未承認）。欠落表は接続計画     |
| 146 | Tomiya beam search AI                   | 手法単体 | #473 台帳 | family候補 `pure_beam_search`。Engine派生を基本案とする（未承認）                   | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 147 | Tomiya flat monte carlo AI              | 手法単体 | #473 台帳 | family候補 `pure_flat_monte_carlo`。Engine派生を基本案とする（未承認）              | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 148 | Tomiya decision tree AI                 | 手法単体 | #473 台帳 | family候補 `pure_decision_tree`。Engine派生を基本案とする（未承認）                 | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 149 | Tomiya random forest AI                 | 手法単体 | #473 台帳 | family候補 `pure_random_forest`。Engine派生を基本案とする（未承認）                 | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 150 | Tomiya gradient boosting AI             | 手法単体 | #473 台帳 | family候補 `pure_gradient_boosting`。Engine派生を基本案とする（未承認）             | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 151 | Tomiya svm AI                           | 手法単体 | #473 台帳 | family候補 `pure_svm`。Engine派生を基本案とする（未承認）                           | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 152 | Tomiya knn AI                           | 手法単体 | #473 台帳 | family候補 `pure_knn`。Engine派生を基本案とする（未承認）                           | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 153 | Tomiya naive bayes AI                   | 手法単体 | #473 台帳 | family候補 `pure_naive_bayes`。Engine派生を基本案とする（未承認）                   | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 154 | Tomiya best first search AI             | 手法単体 | #473 台帳 | family候補 `pure_best_first_search`。Engine派生を基本案とする（未承認）             | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 155 | Tomiya ssstar AI                        | 手法単体 | #473 台帳 | family候補 `pure_ssstar`。Engine派生を基本案とする（未承認）                        | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 156 | Tomiya simulated annealing AI           | 手法単体 | #473 台帳 | family候補 `pure_simulated_annealing`。Engine派生を基本案とする（未承認）           | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 157 | Tomiya tabu search AI                   | 手法単体 | #473 台帳 | family候補 `pure_tabu_search`。Engine派生を基本案とする（未承認）                   | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 158 | Tomiya cma es AI                        | 手法単体 | #473 台帳 | family候補 `pure_cma_es`。Engine派生を基本案とする（未承認）                        | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 159 | Tomiya cross entropy method AI          | 手法単体 | #473 台帳 | family候補 `pure_cross_entropy_method`。Engine派生を基本案とする（未承認）          | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 160 | Tomiya thompson sampling AI             | 手法単体 | #473 台帳 | family候補 `pure_thompson_sampling`。Engine派生を基本案とする（未承認）             | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 161 | Tomiya exp3 AI                          | 手法単体 | #473 台帳 | family候補 `pure_exp3`。Engine派生を基本案とする（未承認）                          | 個別設計有（PURE_REFERENCE_AI_DESIGN.md、未承認）。欠落表は接続計画   |
| 162 | 賢者メリースライム                               | 名前付き | #443    | 依存先の確定後に選定（未選定）                                                    | 欠落リスト未作成。他AIの部品に依存（依存先は未記載）                       |

## 5. 検査と関連

- 本ページは文書だけを変えます。ソースは変えません。Engine・ParticipantRegistry の仕様を変える場合は、別 Issue で主担当が承認します。
- 関連: [AI 構築キューと並列担当の手順](AI_BUILD_QUEUE.md)、[欠落リストの一覧（先頭10体）](GAP_LISTS.md)、[名前なしReference AIの個別設計（#474〜#489）](PURE_REFERENCE_AI_DESIGN.md)、[手法単体AI（Tomiya pure）の構築キュー](PURE_TECHNIQUE_AI_QUEUE.md)、[第1次 Tomiya AI リーグ 参加者名簿](FIRST_LEAGUE_ROSTER.md)、[競技個体Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md)
