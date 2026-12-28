# 公式AI 実装接続の監査と設計欠落一覧 v1

- 目的: 全公式AI（名前付き103体、名前なし手法単体59候補）を既存の Engine・ParticipantRegistry・AI 構築キューへ接続するための監査結果と、設計欠落の一覧を示します。
- 状態: 監査文書（設計の承認はまだ行っていません）
- 承認: 未承認（主担当の判断待ち）
- 最終確認日: 2026-12-28

> **本ページは日本語正本（canonical document）です。** 関連: [AI 実装接続のレビュー（開発側の全件表）](../development/AI_IMPLEMENTATION_CONNECTION_REVIEW.md)、[AI 構築キュー](../development/AI_BUILD_QUEUE.md)、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)。

## 要約

- 既存の `kadoka::shogi::Engine` は、`search(position, limits)` と履歴つきの `search(SearchRequest)` の2つを持ちます。履歴を使う派生は `history_aware()` を true にします。既定では履歴を検証するだけで、千日手の判定は後続の段階です。
- `SearchResult` と `SearchLimits` には、乱数シード・中断（cancel）・固有の目的値（trace）の欄がありません。全 AI の接続で、これらの置き場所を共通に決める必要があります。
- 設計欠落は、共通の欠落が19件（K-01〜K-19）、手法単体の件数の食い違いが2系統、名前付きAIの欠落リストが10体分だけです。名前付きAIの残り93体は、欠落リストが未作成です。
- 学習の有無は「機械学習かどうか」ではなく、対局結果や経験で振る舞いや数値が変わるかで判定します（第4章）。
- 本監査は文書だけを変えます。C++ と Python は変更しません。名前付きAIの Issue 本文は、この監査では個別に読んでいません（K-13）。

## 1. 監査の範囲と根拠

| 項目    | 内容                                                                                                                                                                                                                                                                                                                                       |
| ----- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 対象    | 名前付きAI 103体（表の行。#361 の Shougi man Lv1〜Lv4 の4体と、賢者メリースライム #443 を含む）、名前なし手法単体 59候補                                                                                                                                                                                                                                                         |
| 既存の契約 | `engine/include/kadoka/engine.hpp`、`tools/kadoka_best/include/kadoka/best/participant_registry.hpp`、`runtime/src/turn_runner.cpp`、`tools/training_recipe/include/kadoka/training/training_template_registry.hpp`                                                                                                                         |
| 既存の文書 | [PARTICIPANT_REGISTRY_V1](PARTICIPANT_REGISTRY_V1.md)、[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)、[開発側の全件表](../development/AI_IMPLEMENTATION_CONNECTION_REVIEW.md)、[手法単体の構築キュー](../development/PURE_TECHNIQUE_AI_QUEUE.md)、[名前なし Reference AI の個別設計](../development/PURE_REFERENCE_AI_DESIGN.md)、[欠落リストの一覧](../development/GAP_LISTS.md) |
| 参照の欠落 | 作業指示で挙げられた `doc/ai/OFFICIAL_AI_ARCHITECTURE_AUDIT_V1.md`、`doc/ai/PURE_REFERENCE_CONTRACT_V1.md`、`doc/ai/SEARCH_HISTORY_CONTRACT_V1.md`、`doc/ai/AI_TECHNIQUE_CATALOG_V1.md` は、origin/main に存在しません（K-19）。本監査はそれらの代わりに、上の既存文書と契約を照合しました。                                                                                                    |
| 未照合   | 名前付きAIの Issue 本文（93体の個別照合）。Issue #493 と #428 の本文（K-12）。                                                                                                                                                                                                                                                                                  |

「未確認」は、設計書や Issue 本文を読めなかったものです。実装の有無ではありません。

## 2. 既存契約の確認結果

| 契約                                 | 確認した内容                                                                                                                                                  | 本監査での扱い                                                                                                  |
| ---------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------- |
| `Engine::search(position, limits)` | 純粋仮想関数です。全派生が実装します。                                                                                                                                     | 既存の接続口です。                                                                                                |
| `Engine::search(SearchRequest)`    | 既定では、履歴の空・末尾不一致を `std::invalid_argument` で拒否し、レガシー `search` へ委譲します。                                                                                     | 履歴つき探索の既定の口です。千日手の判定は含みません（engine.hpp の補足）。                                                              |
| `Engine::history_aware()`          | 既定は false です。                                                                                                                                           | 履歴を使う AI だけ true にします（K-02）。                                                                             |
| `SearchRequest`                    | 局面と履歴は参照（借用）です。代入できません。                                                                                                                                 | 対局後に保存しません（共通仕様 C-2）。                                                                                    |
| `SearchLimits`                     | `time_limit`、`node_limit`、`depth_limit` だけです。                                                                                                           | シード・中断の欄がありません（K-14、K-15）。                                                                               |
| `SearchResult`                     | `best_move`、`score_cp`、`nodes`、`depth`、`info`（自由文字列）、`action` です。                                                                                       | 固有の目的値は `info` に入れず、別の trace に残します（K-04）。                                                                |
| `EngineAction`                     | `Move`、`Resign`、`DeclareEnteringKing`、`OfferMutualImpasse` です。                                                                                          | 終局時の表現に使います（C-3）。                                                                                        |
| 合法手の検証                             | `runtime/src/turn_runner.cpp` は、`best_move` が合法手に含まれるかを確かめ、合法手が無い局面を扱います。                                                                               | 合法 fallback の共通関数は見つかりませんでした。engine と tools/kadoka_best の include に、fallback・cancel・seed の語はありません（K-05）。 |
| ParticipantRegistry                | family は ASCII token です。参加者 ID は8 field からの sha256 です。                                                                                                  | `pure_*` は family 候補で、ID そのものではありません。                                                                    |
| 学習の基盤                              | `tools/training_recipe/.../training_template_registry.hpp`、`tools/league_learning/learning_profile.py`、`tools/league_learning/adoption_gate.py` が存在します。 | 学習型の学習プロファイルと採用 gate に使います（C-4）。                                                                         |

## 3. 実装接続の共通仕様（案）

全 AI は、次の仕様に従って接続します。個別の AI で別の方針を取る時は、欠落リストに理由を書き、主担当が承認します。

1. **C-1 Engine 接続**: 既存の `Engine` 派生、または既存の外部エンジン adapter を使います。AI 独自の評価値は `score_cp` と混同しません。校正できる場合だけ `score_cp` へ変換します。固有の目的値は trace に残します。`SearchResult` に存在しない seed・cancel・version を、勝手に追加しません（K-04、K-14、K-15）。
2. **C-2 履歴の扱い**: `SearchRequest` の参照・span を、対局の後に保存しません。永続化するのは、所有する局面表現と履歴 key です。履歴が必要な AI は `history_aware()` を true にします。履歴を使えない時は、偽の履歴を作らず、対応可否を欄に明示します（K-02、K-03、K-16）。
3. **C-3 終局と合法手**: 終局時は既存の `EngineAction` と対局側の規約を使います。合法手が無い時に `Move{}` を返すことを、合法な fallback とみなしません。通常の局面では、予算の開始前に合法な fallback を確保します（K-05）。意図的な誤ルールの AI は、既存の候補拒否の契約を優先します。隠れた合法手の選択で、キャラクターを変えません。
4. **C-4 学習型**: 学習型は、固有の目的・データ選択・採用 gate を設定します。非学習型に学習を強制しません（K-06）。悪手ラベルは、判定元を付けた教師候補です。共通の正解とはみなしません（[#52](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/52)・[#297](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/297)）。
5. **C-5 欠落リスト**: 各 AI の欠落リストには、既存のファイルと型、追加予定のモジュール、依存、固有アルゴリズムの fixture、データ形式、予算停止、リーグ登録、学習の有無を書きます。既存設計の省略は、承認なしに行いません（[AI 構築キュー](../development/AI_BUILD_QUEUE.md)）。
6. **C-6 ParticipantRegistry 登録**: `family`、`kind`、`layer`、`model_id`、`model_version`、`search_config_hash`、`orchestrator_config_hash`、`time_control_config_hash` を、既存の Registry 仕様に従って設定します（K-07）。

## 4. 学習の判定規則

学習の有無は、機械学習かどうかで判断しません。次のいずれかを満たす AI を、学習型とします。

- 対局結果、棋譜、自己対局、リーグの結果、再評価の結果など、経験によって振る舞い・評価係数・閾値・方策・数値が変わる。
- 記憶（経験の蓄積）をもとに次の着手を選ぶ。

次の場合は、学習型としません。

- 固定ルール、固定の評価関数、設定値だけで決まる探索。
- 乱数を使うだけで、乱数の重みや選択確率が経験で変わらない選択（シードを固定しても同様です）。

判定が分かれる例として、ε-greedy の ε が固定なら非学習、経験で減衰するなら学習です。判定は各 AI の欠落リストに理由つきで書きます。学習型の場合は、学習プロファイル（[LEARNING_PROFILE_V1](../training/LEARNING_PROFILE_V1.md)）と採用判定（[LEAGUE_LEARNING_ADOPTION_V1](../training/LEAGUE_LEARNING_ADOPTION_V1.md)）を使います。

この規則は、判定の書き方の案です。文言の確定は主担当の承認が必要です。（#498）

## 5. 設計欠落一覧

### 5.1 共通の欠落（K 番号）

K-01〜K-13 は、[開発側の全件表](../development/AI_IMPLEMENTATION_CONNECTION_REVIEW.md)の3.1節と同じ番号と意味です。K-14〜K-19 は、本監査で新しく確認した欠落です。

| 番号   | 欠落                                                                                                                                            | 対象        | 状態          |
| ---- | --------------------------------------------------------------------------------------------------------------------------------------------- | --------- | ----------- |
| K-01 | 共通部分が未完了です。リーグ投入は、共通部分（時間切れの修正など）に依存します。                                                                                                      | 全件        | 開発側の表を参照    |
| K-02 | 履歴が必要かどうかの欄がありません。`history_aware()` に対応する項目が、AI の設計に無いです。                                                                                     | 全件        | 未設計         |
| K-03 | 履歴を使えない時の legacy overload の方針（偽の履歴を作らない）を、AI ごとに決める欄がありません。                                                                                   | 履歴を使う AI  | 未設計         |
| K-04 | 評価値の校正と、固有の目的値の trace の共通仕様がありません。`SearchResult` を変えるには、別 Issue の承認が必要です。                                                                     | 評価を持つ AI  | 未起票         |
| K-05 | 予算の開始前に合法 fallback を確保する共通関数がありません（engine と tools/kadoka_best の include で確認。runtime の対局処理は未精査です）。                                             | 全件        | 未確認（#498）   |
| K-06 | 学習の有無の欄がありません。第4章の判定規則で、AI ごとに書きます。                                                                                                           | 全件        | 規則案あり（#498） |
| K-07 | 名前付きAIと名前なしAIの family 対応表がありません。                                                                                                              | 全件        | 未起票         |
| K-08 | 手法単体の件数が、文書間で一致しません（5.2節）。                                                                                                                    | 名前なし59件   | 未修正         |
| K-09 | 個別設計の識別子のうち、台帳に無いものが20件あります（5.2節）。開発側の表は18件と書いていて、2件（`pure_cma_es_test`、`pure_cma_es_training`）が抜けています。                                       | 手法単体      | 未修正         |
| K-10 | 名前なし59件のうち42件に、個別設計がありません（完全一致の照合。5.2節）。                                                                                                      | 手法単体42件   | 未設計         |
| K-11 | 賢者メリースライム（#443）が依存する他AIの部品が、設計に書かれていません。                                                                                                      | #443      | 未設計         |
| K-12 | 参照されている #493 と #428 の本文を、本監査では未確認です。                                                                                                          | #493・#428 | 未確認         |
| K-13 | 先頭10体以外の152行（名前付き93体、手法単体59体）には欠落リストがありません。名前付きAIの Issue 本文も、本監査では未照合です。                                                                      | 152行      | 未作成         |
| K-14 | 乱数シードの置き場所がありません。`SearchLimits` と `SearchResult` に seed の欄がなく、乱数を使う AI の再現性が決まりません。C-1 に従い、設定と実行 context で管理する案です（仮の値、#498）。                  | 乱数を使う AI  | 未決定（#498）   |
| K-15 | 探索の中断（cancel）の手段がありません。`SearchLimits` は時間・ノード・深さの制限だけです。runtime 側の停止規則は本監査で未精査です。                                                             | 全件        | 未確認（#498）   |
| K-16 | 千日手の判定と探索の統合が後続の段階です（engine.hpp の補足）。履歴を使う AI の千日手の扱いが決まっていません。                                                                               | 履歴を使う AI  | 未設計         |
| K-17 | 名前付きAIと手法単体の重複照合（#473 の「保留・統合」の規則）が完了していません。統合が決まるまで、手法単体の件数は変わります。                                                                           | 手法単体・名前付き | 未完了         |
| K-18 | 目次（doc/README.md）の件数が、台帳と食い違います（5.2節）。                                                                                                        | 目次        | 未修正         |
| K-19 | 作業指示で挙げられた4文書（OFFICIAL_AI_ARCHITECTURE_AUDIT_V1、PURE_REFERENCE_CONTRACT_V1、SEARCH_HISTORY_CONTRACT_V1、AI_TECHNIQUE_CATALOG_V1）が、リポジトリに存在しません。 | 参照        | 未作成（#498）   |

### 5.2 手法単体（名前なし59候補）の照合

完全一致による照合の結果です。名前の違いによる対応は、まだ確認していません。

| 項目                                          | 件数                                                           | 内容                                                                    |
| ------------------------------------------- | ------------------------------------------------------------ | --------------------------------------------------------------------- |
| 台帳（PURE_TECHNIQUE_AI_QUEUE.md）の識別子          | 59                                                           | 名前なし候補の正です。                                                           |
| 個別設計（PURE_REFERENCE_AI_DESIGN.md）の識別子（重複除く） | 37                                                           | 台帳と一致するのは17件です。                                                       |
| 台帳にあり、個別設計が無い                               | 42                                                           | K-10。開発側の3.2節と一致します。                                                  |
| 個別設計にあり、台帳に無い                               | 20                                                           | K-09。開発側の表は18件です。抜けは `pure_cma_es_test`、`pure_cma_es_training` の2件です。 |
| 目次（doc/README.md）の記載                        | 手法単体の行に「86件、判断保留8件」と「59件、判断保留8件」が並存（名前付きの行も「103体」と「101体」が並存） | K-08、K-18。台帳の59件、名前付き103体が正です。                                        |

台帳にあり、個別設計が無い42件の一覧は、[開発側の3.2節](../development/AI_IMPLEMENTATION_CONNECTION_REVIEW.md)にあります。個別設計の名前だけが違う候補（例: `pure_best_first` と `pure_best_first_search`、`pure_thompson` と `pure_thompson_sampling`）は、重複照合で確定します（K-17）。

### 5.3 名前付きAI（103体）の欠落リスト

| 区分              | 体数  | 状態                                                                                                                                   |
| --------------- | --- | ------------------------------------------------------------------------------------------------------------------------------------ |
| 欠落リストがある（先頭10体） | 10  | かたいやつ、湯のみコウモリ、つめるやつ、願いの大樹、番犬ヌーヌー、おばけ まる、おばけ かどか、まだない世界、砂漠のおてんば姫、雪の村の死神ユキムラ。[欠落リストの一覧](../development/GAP_LISTS.md)に、未確認と未実装の件数があります。 |
| 欠落リストが未作成       | 93  | K-13。Issue 本文の照合が必要です。このうち、賢者メリースライム（#443、K-11）は依存先が未確定です。Shougi man Lv1〜Lv4（#361、4体）は Lv 別の設計が未分割です。                                |

### 5.4 手法単体59件の照合表（#498）

完全一致の照合（5.2節）を、1件ごとに示します。設計書の別名・試験名は、接頭辞による推定です。推定は未確認であり、重複の判定ではありません（K-17）。

| 台帳の識別子                               | 個別設計     | 設計書の別名・試験名（推定、未確認）                                                                                          | 判定                     |
| ------------------------------------ | -------- | ----------------------------------------------------------------------------------------------------------- | ---------------------- |
| `pure_continual_learning`            | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_decision_transformer`          | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_trajectory_transformer`        | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_episodic_memory`               | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_information_gain_search`       | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_meta_learning`                 | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_novelty_search`                | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_quality_diversity`             | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_successor_features_gpi`        | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_uniform_random`                | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_softmax_move_sampling`         | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_epsilon_greedy`                | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_genetic_programming_evaluator` | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_minimax`                       | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_alpha_beta`                    | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_mcts_uct`                      | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_mcts_puct`                     | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_proof_number_search`           | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_evaluation`                    | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_policy`                        | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_value`                         | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_policy_value`                  | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_tree`                          | なし       | `pure_tree_test`                                                                                            | 個別設計なし（K-10）           |
| `pure_random_avoid`                  | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_td_lambda`                     | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_q_learning`                    | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_sarsa`                         | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_dqn`                           | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_reinforce`                     | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_actor_critic`                  | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_ppo`                           | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_supervised_policy`             | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_cfr`                           | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_muzero`                        | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_alphazero`                     | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_expert_iteration`              | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_nnue`                          | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_median_rank_random`            | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_median_score_random`           | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_topk_random`                   | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_rank_sampling`                 | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_uncertainty_random`            | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_random_branch_point`           | なし       | -                                                                                                           | 個別設計なし（K-10）           |
| `pure_beam_search`                   | あり（#474） | -                                                                                                           | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_flat_monte_carlo`              | あり（#475） | `pure_flat_monte_carlo_league`, `pure_flat_monte_carlo_match_test`, `pure_flat_monte_carlo_test`            | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_decision_tree`                 | あり（#476） | -                                                                                                           | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_random_forest`                 | あり（#477） | -                                                                                                           | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_gradient_boosting`             | あり（#478） | -                                                                                                           | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_svm`                           | あり（#479） | -                                                                                                           | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_knn`                           | あり（#480） | -                                                                                                           | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_naive_bayes`                   | あり（#481） | -                                                                                                           | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_best_first_search`             | あり（#482） | `pure_best_first`, `pure_best_first_core_test`, `pure_best_first_match_test`, `pure_best_first_search_test` | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_ssstar`                        | あり（#483） | -                                                                                                           | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_simulated_annealing`           | あり（#484） | `pure_annealing_engine`, `pure_simulated_annealing_match`, `pure_simulated_annealing_test`                  | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_tabu_search`                   | あり（#485） | `pure_tabu_engine`, `pure_tabu_match`, `pure_tabu_participant`, `pure_tabu_search_test`                     | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_cma_es`                        | あり（#486） | `pure_cma_es_test`, `pure_cma_es_training`                                                                  | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_cross_entropy_method`          | あり（#487） | -                                                                                                           | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_thompson_sampling`             | あり（#488） | `pure_thompson`, `pure_thompson_league`, `pure_thompson_test`                                               | 個別設計あり（承認状態は対象一覧の表を参照） |
| `pure_exp3`                          | あり（#489） | -                                                                                                           | 個別設計あり（承認状態は対象一覧の表を参照） |

台帳にない設計書の識別子は、上の別名に含めました。判断に残すもの（Negamax・PVS・NegaScout は対象外、Expectimax は確率モデルを明示する実験に限る）は、台帳の「判断に残すもの」に従います。

## 6. 仮の値（#498）

- 乱数シードの置き場所（C-1、K-14）: 設定と実行 context で管理する案です。仮の値、#498。
- 中断の扱い（K-15）: 本監査では決めません。既存の runtime の停止規則を確認してから決めます。#498。
- 学習の判定規則（第4章）: 判定の書き方の案です。仮の値、#498。

## 7. 検査と残り

- 検査: `python3 tools/check_docs.py doc`、`python3 tools/check_links.py doc/README.md`、`python3 tools/check_shortcuts.py --base origin/main --head HEAD`、mdformat（gfm・frontmatter）。
- 残り: 名前付きAIの Issue 本文の照合（K-13）、#493・#428 の確認（K-12）、重複照合（K-17）、件数の修正（K-08、K-09、K-18）、参照文書の作成または参照の修正（K-19）、共通の別 Issue の起票（K-04、K-07）。
- 本監査は設計レビューです。実装・承認・テスト完了を意味しません。

## 8. 承認

- 承認: 未承認（主担当の判断待ち）
