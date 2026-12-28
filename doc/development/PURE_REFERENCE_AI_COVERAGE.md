# 名前なしAIの対応台帳（#473）

- 目的: #473 の全候補に、既存設計か対象外理由を1つずつ対応させ、名前なしAIの総数を確定します。
- 状態: 現行
- 最終確認日: 2026-12-28

## 要約

名前なし手法単体AIは **58体** です。内訳は、個別Issueを持つ16体（#474〜#489）と、[個別設計](PURE_REFERENCE_AI_METHODS.md) の42体です。59候補のうち `pure_supervised_policy` を `pure_policy` に統合しました。
対象外の判定は、識別子と出典Issueの単位で行いました。出典Issueの本文を1件ずつ読んだ照合ではありません。名前付きかどうかは [参加者名簿](FIRST_LEAGUE_ROSTER.md) の掲載で判定しています。判定を変える根拠が出たら、行を直します。元の台帳は [#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473) の本文です。

## 確定した一覧（58体）

| 番号 | 識別子 | 表示名 | 設計 |
| --- | --- | --- | --- |
| 1 | `pure_continual_learning` | Tomiya continual learning AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 2 | `pure_decision_transformer` | Tomiya decision transformer AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 3 | `pure_trajectory_transformer` | Tomiya trajectory transformer AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 4 | `pure_episodic_memory` | Tomiya episodic memory AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 5 | `pure_information_gain_search` | Tomiya information gain search AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 6 | `pure_meta_learning` | Tomiya meta learning AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 7 | `pure_novelty_search` | Tomiya novelty search AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 8 | `pure_quality_diversity` | Tomiya quality diversity AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 9 | `pure_successor_features_gpi` | Tomiya successor features gpi AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 10 | `pure_uniform_random` | Tomiya uniform random AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 11 | `pure_softmax_move_sampling` | Tomiya softmax move sampling AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 12 | `pure_epsilon_greedy` | Tomiya epsilon greedy AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 13 | `pure_genetic_programming_evaluator` | Tomiya genetic programming evaluator AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 14 | `pure_minimax` | Tomiya minimax AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 15 | `pure_alpha_beta` | Tomiya alpha beta AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 16 | `pure_mcts_uct` | Tomiya mcts uct AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 17 | `pure_mcts_puct` | Tomiya mcts puct AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 18 | `pure_proof_number_search` | Tomiya proof number search AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 19 | `pure_evaluation` | Tomiya evaluation AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 20 | `pure_policy` | Tomiya policy AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 21 | `pure_value` | Tomiya value AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 22 | `pure_policy_value` | Tomiya policy value AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 23 | `pure_tree` | Tomiya tree AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 24 | `pure_random_avoid` | Tomiya random avoid AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 25 | `pure_td_lambda` | Tomiya td lambda AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 26 | `pure_q_learning` | Tomiya q learning AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 27 | `pure_sarsa` | Tomiya sarsa AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 28 | `pure_dqn` | Tomiya dqn AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 29 | `pure_reinforce` | Tomiya reinforce AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 30 | `pure_actor_critic` | Tomiya actor critic AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 31 | `pure_ppo` | Tomiya ppo AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 32 | `pure_cfr` | Tomiya cfr AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 33 | `pure_muzero` | Tomiya muzero AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 34 | `pure_alphazero` | Tomiya alphazero AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 35 | `pure_expert_iteration` | Tomiya expert iteration AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 36 | `pure_nnue` | Tomiya nnue AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 37 | `pure_median_rank_random` | Tomiya median rank random AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 38 | `pure_median_score_random` | Tomiya median score random AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 39 | `pure_topk_random` | Tomiya topk random AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 40 | `pure_rank_sampling` | Tomiya rank sampling AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 41 | `pure_uncertainty_random` | Tomiya uncertainty random AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 42 | `pure_random_branch_point` | Tomiya random branch point AI | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 43 | `pure_beam_search` | Tomiya beam search AI | [#474の節](PURE_REFERENCE_AI_DESIGN.md) |
| 44 | `pure_flat_monte_carlo` | Tomiya flat monte carlo AI | [#475の節](PURE_REFERENCE_AI_DESIGN.md) |
| 45 | `pure_decision_tree` | Tomiya decision tree AI | [#476の節](PURE_REFERENCE_AI_DESIGN.md) |
| 46 | `pure_random_forest` | Tomiya random forest AI | [#477の節](PURE_REFERENCE_AI_DESIGN.md) |
| 47 | `pure_gradient_boosting` | Tomiya gradient boosting AI | [#478の節](PURE_REFERENCE_AI_DESIGN.md) |
| 48 | `pure_svm` | Tomiya svm AI | [#479の節](PURE_REFERENCE_AI_DESIGN.md) |
| 49 | `pure_knn` | Tomiya knn AI | [#480の節](PURE_REFERENCE_AI_DESIGN.md) |
| 50 | `pure_naive_bayes` | Tomiya naive bayes AI | [#481の節](PURE_REFERENCE_AI_DESIGN.md) |
| 51 | `pure_best_first_search` | Tomiya best first search AI | [#482の節](PURE_REFERENCE_AI_DESIGN.md) |
| 52 | `pure_ssstar` | Tomiya ssstar AI | [#483の節](PURE_REFERENCE_AI_DESIGN.md) |
| 53 | `pure_simulated_annealing` | Tomiya simulated annealing AI | [#484の節](PURE_REFERENCE_AI_DESIGN.md) |
| 54 | `pure_tabu_search` | Tomiya tabu search AI | [#485の節](PURE_REFERENCE_AI_DESIGN.md) |
| 55 | `pure_cma_es` | Tomiya cma es AI | [#486の節](PURE_REFERENCE_AI_DESIGN.md) |
| 56 | `pure_cross_entropy_method` | Tomiya cross entropy method AI | [#487の節](PURE_REFERENCE_AI_DESIGN.md) |
| 57 | `pure_thompson_sampling` | Tomiya thompson sampling AI | [#488の節](PURE_REFERENCE_AI_DESIGN.md) |
| 58 | `pure_exp3` | Tomiya exp3 AI | [#489の節](PURE_REFERENCE_AI_DESIGN.md) |

## 研究手法 #219〜#293 の対応

| Issue | 対応 |
| --- | --- |
| #219 | 部品の複合。要素は `pure_cfr` と `pure_alphazero` |
| #220 | 基盤（AIプール学習） |
| #221 | `pure_muzero` |
| #222 | `pure_muzero` のpreset（将棋は合法手を全列挙できる） |
| #223 | `pure_mcts_puct` の置換表preset |
| #224 | 対象外: 麻雀の不完全情報向け |
| #225 | 対象外: 不完全情報向け |
| #226 | 対象外: Tetris起点。将棋の潜在モデル比較は `pure_muzero` |
| #227 | `pure_gradient_boosting` の学習preset |
| #228 | 部品（データ生成） |
| #229 | `pure_cfr` |
| #230 | `pure_cfr` の研究preset（麻雀向け） |
| #231 | 対象外: 不完全情報の混合戦略向け |
| #232 | `pure_alphazero` のpreset |
| #233 | `pure_expert_iteration` |
| #234 | 基盤（リーグの役割） |
| #235 | 基盤（学習設定の進化） |
| #236 | `pure_quality_diversity` |
| #237 | 基盤（研究枠） |
| #238 | 基盤（学習データの再利用） |
| #239 | 対象外: 評価方法 |
| #240 | 基盤（リーグ運営） |
| #241 | 部品（蒸留） |
| #242 | 部品（時間配分） |
| #243 | 部品（切り替え器） |
| #244 | `pure_nnue` |
| #245 | `pure_decision_transformer` と `pure_trajectory_transformer` の土台 |
| #246 | `pure_decision_transformer` |
| #247 | `pure_trajectory_transformer` |
| #248 | 部品（構造の比較preset） |
| #249 | `pure_cma_es` |
| #250 | `pure_novelty_search` |
| #251 | 部品（重み統合） |
| #252 | 部品（学習の安定化） |
| #253 | 部品（モデル統合） |
| #254 | 部品（手の並べ替え） |
| #255 | 部品（探索の延長と削減） |
| #256 | `pure_policy_value` の予算preset |
| #257 | 部品（候補生成） |
| #258 | 対象外: 他ゲーム間の転移 |
| #259 | `pure_successor_features_gpi` |
| #260 | `pure_value` の出力preset |
| #261 | 対象外: 診断 |
| #262 | 部品（ensemble学習） |
| #263 | 部品（データ選択） |
| #264 | 部品（学習データ） |
| #265 | 対象外: 診断 |
| #266 | 部品（ネットワーク構造。第4次の分離方針） |
| #267 | 部品（対称性） |
| #268 | `pure_episodic_memory` の検索preset |
| #269 | `pure_episodic_memory` |
| #270 | `pure_continual_learning` |
| #271 | `pure_continual_learning` のreplay preset |
| #272 | `pure_meta_learning` |
| #273 | 部品（小型モデル生成） |
| #274 | 部品（中期方針の表現） |
| #275 | 部品（データ生成）。多様性の個体は `pure_quality_diversity` |
| #276 | 部品（学習補助） |
| #277 | 部品（事前学習） |
| #278 | 対象外: 麻雀の多人数向け |
| #279 | 対象外: 不完全情報向けの蒸留 |
| #280 | 対象外: 診断 |
| #281 | 基盤（実験の自動化） |
| #282 | 基盤（対抗AIの生成） |
| #283 | 基盤（概念辞書） |
| #284 | `pure_information_gain_search` のpreset |
| #285 | `pure_information_gain_search` |
| #286 | 部品（相手の推定） |
| #287 | 部品（学習目的の変種） |
| #288 | 部品（局面生成） |
| #289 | 対象外: 診断 |
| #290 | 部品（教師生成） |
| #291 | 対象外: 評価方法 |
| #292 | 対象外: 他ゲーム間の蒸留 |
| #293 | 基盤（研究の記録） |

## #205 の識別子なし手法の対応

| 手法 | 対応 |
| --- | --- |
| Random、Weighted Random | `pure_uniform_random`、`pure_softmax_move_sampling` |
| Greedy、1手読み、手作り評価 | `pure_evaluation` |
| Minimax、NegaMax | `pure_minimax` |
| Alpha-Beta、反復深化、Aspiration Window、置換表、手の並べ替え | `pure_alpha_beta` とそのpreset |
| Expectimax | 対象外: 通常の将棋に確率遷移が無い |
| MCTS、UCT、PUCT | `pure_mcts_uct`、`pure_mcts_puct` |
| Beam、Best-first | `pure_beam_search`、`pure_best_first_search` |
| 線形・ロジスティック評価 | `pure_value` のpreset |
| TD、n-step、Policy、Value、Q、Policy+Value | `pure_td_lambda`、`pure_policy`、`pure_value`、`pure_q_learning`、`pure_policy_value` |
| Advantage-weighted Policy | `pure_actor_critic` のpreset |
| Offline RL | `pure_decision_transformer` |
| 蒸留、ensemble、MoE、multi-task、curriculum、self-play、league、PBT、相手モデル、データ強化、統合・意思決定系 | 対象外: 部品または基盤（単独の着手方式ではない） |

## 抽出候補353件の対応

| 判定 | 件数 |
| --- | --- |
| 対象外（名前付きの内部機能） | 310 |
| 対象外（将棋に不適用） | 3 |
| 対局個体 | 19 |
| 統合 | 12 |
| 対象外（構成preset） | 5 |
| 対象外（部品） | 4 |

確定した58体のうち、353件の台帳に無い識別子は、第6次と第8次・第9次で追加した標準手法です。

| 番号 | 識別子 | 出典 | 判定 | 対応・理由 |
| --- | --- | --- | --- | --- |
| 1 | `pure_active_king` | #342 | 対象外（名前付きの内部機能） | #342 のAIが持つ機能・設定。研究presetとして残す |
| 2 | `pure_active_research_scheduler` | #406 | 対象外（名前付きの内部機能） | #406 のAIが持つ機能・設定。研究presetとして残す |
| 3 | `pure_active_rule_discovery` | #328 | 対象外（将棋に不適用） | ルール発見の研究。将棋は共通Coreが合法手を与える |
| 4 | `pure_advanced_knight_attack` | #348 | 対象外（名前付きの内部機能） | #348 のAIが持つ機能・設定。研究presetとして残す |
| 5 | `pure_adversarial_move_justification` | #332 #333 | 対象外（名前付きの内部機能） | #333 のAIが持つ機能・設定。研究presetとして残す |
| 6 | `pure_all_in_budget` | #394 | 対象外（名前付きの内部機能） | #394 のAIが持つ機能・設定。研究presetとして残す |
| 7 | `pure_ant_colony_move_selection` | #324 | 対象外（名前付きの内部機能） | #324 のAIが持つ機能・設定。研究presetとして残す |
| 8 | `pure_anytime_regret_search` | #374 | 対象外（名前付きの内部機能） | #374 のAIが持つ機能・設定。研究presetとして残す |
| 9 | `pure_art_progress` | #370 | 対象外（名前付きの内部機能） | #370 のAIが持つ機能・設定。研究presetとして残す |
| 10 | `pure_art_trajectory_search` | #370 | 対象外（名前付きの内部機能） | #370 のAIが持つ機能・設定。研究presetとして残す |
| 11 | `pure_asymmetric_search_complexity` | #326 | 対象外（名前付きの内部機能） | #326 のAIが持つ機能・設定。研究presetとして残す |
| 12 | `pure_attack_graph` | #377 #403 | 対象外（名前付きの内部機能） | #377 #403 のAIが持つ機能・設定。研究presetとして残す |
| 13 | `pure_attack_seismic` | #390 | 対象外（名前付きの内部機能） | #390 のAIが持つ機能・設定。研究presetとして残す |
| 14 | `pure_bank_score` | #389 | 対象外（名前付きの内部機能） | #389 のAIが持つ機能・設定。研究presetとして残す |
| 15 | `pure_best_of_random_k` | #353 | 対象外（名前付きの内部機能） | #353 のAIが持つ機能・設定。研究presetとして残す |
| 16 | `pure_birth_death_population` | #391 | 対象外（名前付きの内部機能） | #391 のAIが持つ機能・設定。研究presetとして残す |
| 17 | `pure_bishop_drop_geometry` | #349 | 対象外（名前付きの内部機能） | #349 のAIが持つ機能・設定。研究presetとして残す |
| 18 | `pure_board_aesthetic_selector` | #370 | 対象外（名前付きの内部機能） | #370 のAIが持つ機能・設定。研究presetとして残す |
| 19 | `pure_board_art_renderer` | #370 | 対象外（名前付きの内部機能） | #370 のAIが持つ機能・設定。研究presetとして残す |
| 20 | `pure_board_attention` | #402 | 対象外（名前付きの内部機能） | #402 のAIが持つ機能・設定。研究presetとして残す |
| 21 | `pure_board_convnext` | #398 | 対象外（名前付きの内部機能） | #398 のAIが持つ機能・設定。研究presetとして残す |
| 22 | `pure_board_convnext_grn` | #398 | 対象外（名前付きの内部機能） | #398 のAIが持つ機能・設定。研究presetとして残す |
| 23 | `pure_board_fused_mbconv` | #399 | 対象外（名前付きの内部機能） | #399 のAIが持つ機能・設定。研究presetとして残す |
| 24 | `pure_board_ghostnet` | #401 | 対象外（名前付きの内部機能） | #401 のAIが持つ機能・設定。研究presetとして残す |
| 25 | `pure_board_mbconv` | #399 | 対象外（名前付きの内部機能） | #399 のAIが持つ機能・設定。研究presetとして残す |
| 26 | `pure_board_mbconv_se` | #399 | 対象外（名前付きの内部機能） | #399 のAIが持つ機能・設定。研究presetとして残す |
| 27 | `pure_board_mobilenet` | #400 | 対象外（名前付きの内部機能） | #400 のAIが持つ機能・設定。研究presetとして残す |
| 28 | `pure_board_state_delta` | #359 | 対象外（名前付きの内部機能） | #359 のAIが持つ機能・設定。研究presetとして残す |
| 29 | `pure_bougyoku_constrained_search` | #342 | 対象外（名前付きの内部機能） | #342 のAIが持つ機能・設定。研究presetとして残す |
| 30 | `pure_bougyoku_policy` | #342 | 対象外（名前付きの内部機能） | #342 のAIが持つ機能・設定。研究presetとして残す |
| 31 | `pure_box_territory` | #340 | 対象外（名前付きの内部機能） | #340 のAIが持つ機能・設定。研究presetとして残す |
| 32 | `pure_breadth_search` | #416 | 対象外（名前付きの内部機能） | #416 のAIが持つ機能・設定。研究presetとして残す |
| 33 | `pure_break_responsibility` | #347 | 対象外（名前付きの内部機能） | #347 のAIが持つ機能・設定。研究presetとして残す |
| 34 | `pure_buzzer_beater` | #405 | 対象外（名前付きの内部機能） | #405 のAIが持つ機能・設定。研究presetとして残す |
| 35 | `pure_candidate_rescue` | #353 | 対象外（名前付きの内部機能） | #353 のAIが持つ機能・設定。研究presetとして残す |
| 36 | `pure_capture_growth_search` | #325 | 対象外（名前付きの内部機能） | #325 のAIが持つ機能・設定。研究presetとして残す |
| 37 | `pure_catastrophe_aversion` | #376 | 対象外（名前付きの内部機能） | #376 のAIが持つ機能・設定。研究presetとして残す |
| 38 | `pure_check_chain_avoidance` | #410 | 対象外（名前付きの内部機能） | #410 のAIが持つ機能・設定。研究presetとして残す |
| 39 | `pure_check_probability` | #410 | 対象外（名前付きの内部機能） | #410 のAIが持つ機能・設定。研究presetとして残す |
| 40 | `pure_check_route_suppression` | #410 | 対象外（名前付きの内部機能） | #410 のAIが持つ機能・設定。研究presetとして残す |
| 41 | `pure_classical_onigoroshi` | #348 | 対象外（名前付きの内部機能） | #348 のAIが持つ機能・設定。研究presetとして残す |
| 42 | `pure_cnn_global_attention` | #402 | 対象外（名前付きの内部機能） | #402 のAIが持つ機能・設定。研究presetとして残す |
| 43 | `pure_cnn_gnn_fusion` | #404 | 対象外（名前付きの内部機能） | #404 のAIが持つ機能・設定。研究presetとして残す |
| 44 | `pure_cnn_gnn_guided_search` | #404 | 対象外（名前付きの内部機能） | #404 のAIが持つ機能・設定。研究presetとして残す |
| 45 | `pure_competing_hypotheses` | #418 | 対象外（名前付きの内部機能） | #418 のAIが持つ機能・設定。研究presetとして残す |
| 46 | `pure_composite_symmetry` | #369 | 対象外（名前付きの内部機能） | #369 のAIが持つ機能・設定。研究presetとして残す |
| 47 | `pure_compute_conserving_search` | #327 | 対象外（名前付きの内部機能） | #327 のAIが持つ機能・設定。研究presetとして残す |
| 48 | `pure_contact_avoidance` | #395 | 対象外（名前付きの内部機能） | #395 のAIが持つ機能・設定。研究presetとして残す |
| 49 | `pure_contact_graph_delta` | #359 | 対象外（名前付きの内部機能） | #359 のAIが持つ機能・設定。研究presetとして残す |
| 50 | `pure_continual_learning` | #317 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 51 | `pure_control_map_delta` | #359 | 対象外（名前付きの内部機能） | #359 のAIが持つ機能・設定。研究presetとして残す |
| 52 | `pure_convnext_guided_search` | #398 | 対象外（名前付きの内部機能） | #398 のAIが持つ機能・設定。研究presetとして残す |
| 53 | `pure_convnext_policy` | #398 | 対象外（名前付きの内部機能） | #398 のAIが持つ機能・設定。研究presetとして残す |
| 54 | `pure_convnext_policy_value` | #398 | 対象外（名前付きの内部機能） | #398 のAIが持つ機能・設定。研究presetとして残す |
| 55 | `pure_convnext_value` | #398 | 対象外（名前付きの内部機能） | #398 のAIが持つ機能・設定。研究presetとして残す |
| 56 | `pure_counterfactual_move_credit` | #371 | 対象外（名前付きの内部機能） | #371 のAIが持つ機能・設定。研究presetとして残す |
| 57 | `pure_coverage_directed_exploration` | #350 | 対象外（名前付きの内部機能） | #350 のAIが持つ機能・設定。研究presetとして残す |
| 58 | `pure_coverage_expansion` | #351 | 対象外（名前付きの内部機能） | #351 のAIが持つ機能・設定。研究presetとして残す |
| 59 | `pure_critical_prerequisite` | #387 | 対象外（名前付きの内部機能） | #387 のAIが持つ機能・設定。研究presetとして残す |
| 60 | `pure_cvar_regret` | #374 | 対象外（名前付きの内部機能） | #374 のAIが持つ機能・設定。研究presetとして残す |
| 61 | `pure_cycle_stability` | #356 | 対象外（名前付きの内部機能） | #356 のAIが持つ機能・設定。研究presetとして残す |
| 62 | `pure_debt_ledger` | #389 | 対象外（名前付きの内部機能） | #389 のAIが持つ機能・設定。研究presetとして残す |
| 63 | `pure_decision_compression_selector` | #327 | 対象外（名前付きの内部機能） | #327 のAIが持つ機能・設定。研究presetとして残す |
| 64 | `pure_decision_transformer` | #317 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 65 | `pure_default_risk` | #389 | 対象外（名前付きの内部機能） | #389 のAIが持つ機能・設定。研究presetとして残す |
| 66 | `pure_defense_bond_graph` | #339 | 対象外（名前付きの内部機能） | #339 のAIが持つ機能・設定。研究presetとして残す |
| 67 | `pure_defensive_resource_allocation` | #339 | 対象外（名前付きの内部機能） | #339 のAIが持つ機能・設定。研究presetとして残す |
| 68 | `pure_delayed_credit` | #371 | 対象外（名前付きの内部機能） | #371 のAIが持つ機能・設定。研究presetとして残す |
| 69 | `pure_density_competition` | #391 | 対象外（名前付きの内部機能） | #391 のAIが持つ機能・設定。研究presetとして残す |
| 70 | `pure_diamond_mino_book` | #339 | 対象外（名前付きの内部機能） | #339 のAIが持つ機能・設定。研究presetとして残す |
| 71 | `pure_diamond_mino_territory` | #339 | 対象外（名前付きの内部機能） | #339 のAIが持つ機能・設定。研究presetとして残す |
| 72 | `pure_dice_gated_search` | #335 | 対象外（名前付きの内部機能） | #335 のAIが持つ機能・設定。研究presetとして残す |
| 73 | `pure_dijkstra_attack_route` | #377 | 対象外（名前付きの内部機能） | #377 のAIが持つ機能・設定。研究presetとして残す |
| 74 | `pure_disengagement_gain` | #395 | 対象外（名前付きの内部機能） | #395 のAIが持つ機能・設定。研究presetとして残す |
| 75 | `pure_domain_escape` | #344 | 対象外（名前付きの内部機能） | #344 のAIが持つ機能・設定。研究presetとして残す |
| 76 | `pure_downstream_novelty` | #350 | 対象外（名前付きの内部機能） | #350 のAIが持つ機能・設定。研究presetとして残す |
| 77 | `pure_draw_funnel` | #356 | 対象外（名前付きの内部機能） | #356 のAIが持つ機能・設定。研究presetとして残す |
| 78 | `pure_dual_branch_policy_value` | #404 | 対象外（名前付きの内部機能） | #404 のAIが持つ機能・設定。研究presetとして残す |
| 79 | `pure_dual_claw_attack` | #341 | 対象外（名前付きの内部機能） | #341 のAIが持つ機能・設定。研究presetとして残す |
| 80 | `pure_dynamic_cascade` | #359 | 対象外（名前付きの内部機能） | #359 のAIが持つ機能・設定。研究presetとして残す |
| 81 | `pure_dynamic_position` | #359 | 統合 | `pure_board_state_delta` の設定・実装差（代表も通常リーグ外） |
| 82 | `pure_ecovote` | #391 | 対象外（名前付きの内部機能） | #391 のAIが持つ機能・設定。研究presetとして残す |
| 83 | `pure_efficientnet_guided_search` | #399 | 対象外（名前付きの内部機能） | #399 のAIが持つ機能・設定。研究presetとして残す |
| 84 | `pure_efficientnet_policy` | #399 | 対象外（名前付きの内部機能） | #399 のAIが持つ機能・設定。研究presetとして残す |
| 85 | `pure_efficientnet_policy_value` | #399 | 対象外（名前付きの内部機能） | #399 のAIが持つ機能・設定。研究presetとして残す |
| 86 | `pure_efficientnet_value` | #399 | 対象外（名前付きの内部機能） | #399 のAIが持つ機能・設定。研究presetとして残す |
| 87 | `pure_end_to_end_policy_value` | #320 | 対象外（名前付きの内部機能） | #320 のAIが持つ機能・設定。研究presetとして残す |
| 88 | `pure_endability` | #405 | 対象外（名前付きの内部機能） | #405 のAIが持つ機能・設定。研究presetとして残す |
| 89 | `pure_episodic_memory` | #317 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 90 | `pure_epsilon_greedy` | #207 #352 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 91 | `pure_escape_graph` | #340 | 対象外（名前付きの内部機能） | #340 のAIが持つ機能・設定。研究presetとして残す |
| 92 | `pure_escape_network` | #395 | 対象外（名前付きの内部機能） | #395 のAIが持つ機能・設定。研究presetとして残す |
| 93 | `pure_escape_value` | #376 | 対象外（名前付きの内部機能） | #376 のAIが持つ機能・設定。研究presetとして残す |
| 94 | `pure_evaluator_objection` | #419 | 対象外（名前付きの内部機能） | #419 のAIが持つ機能・設定。研究presetとして残す |
| 95 | `pure_evaluator_rebuttal` | #419 | 対象外（名前付きの内部機能） | #419 のAIが持つ機能・設定。研究presetとして残す |
| 96 | `pure_evolutionary_swarm_game_ai` | #324 | 対象外（名前付きの内部機能） | #324 のAIが持つ機能・設定。研究presetとして残す |
| 97 | `pure_exact_league_lookup` | #345 | 対象外（名前付きの内部機能） | #345 のAIが持つ機能・設定。研究presetとして残す |
| 98 | `pure_exact_library_retrieval` | #406 | 対象外（名前付きの内部機能） | #406 のAIが持つ機能・設定。研究presetとして残す |
| 99 | `pure_expected_regret` | #374 | 対象外（名前付きの内部機能） | #374 のAIが持つ機能・設定。研究presetとして残す |
| 100 | `pure_familiarity_decay` | #344 | 対象外（名前付きの内部機能） | #344 のAIが持つ機能・設定。研究presetとして残す |
| 101 | `pure_fate_break_objective` | #387 | 対象外（名前付きの内部機能） | #387 のAIが持つ機能・設定。研究presetとして残す |
| 102 | `pure_fate_graph` | #387 | 対象外（名前付きの内部機能） | #387 のAIが持つ機能・設定。研究presetとして残す |
| 103 | `pure_fault_line` | #390 | 対象外（名前付きの内部機能） | #390 のAIが持つ機能・設定。研究presetとして残す |
| 104 | `pure_fear_amplification` | #376 | 対象外（名前付きの内部機能） | #376 のAIが持つ機能・設定。研究presetとして残す |
| 105 | `pure_fear_search` | #376 | 対象外（名前付きの内部機能） | #376 のAIが持つ機能・設定。研究presetとして残す |
| 106 | `pure_feature_forgetting` | #392 | 対象外（名前付きの内部機能） | #392 のAIが持つ機能・設定。研究presetとして残す |
| 107 | `pure_first_nonnegative` | #358 | 対象外（名前付きの内部機能） | #358 のAIが持つ機能・設定。研究presetとして残す |
| 108 | `pure_flow_continuation` | #372 | 対象外（名前付きの内部機能） | #372 のAIが持つ機能・設定。研究presetとして残す |
| 109 | `pure_flow_meter` | #372 | 対象外（名前付きの内部機能） | #372 のAIが持つ機能・設定。研究presetとして残す |
| 110 | `pure_flow_reset` | #372 | 対象外（名前付きの内部機能） | #372 のAIが持つ機能・設定。研究presetとして残す |
| 111 | `pure_forced_commitment` | #347 | 対象外（名前付きの内部機能） | #347 のAIが持つ機能・設定。研究presetとして残す |
| 112 | `pure_forcingness` | #343 | 対象外（名前付きの内部機能） | #343 のAIが持つ機能・設定。研究presetとして残す |
| 113 | `pure_foreshadow_score` | #371 | 対象外（名前付きの内部機能） | #371 のAIが持つ機能・設定。研究presetとして残す |
| 114 | `pure_foreshadow_search` | #371 | 対象外（名前付きの内部機能） | #371 のAIが持つ機能・設定。研究presetとして残す |
| 115 | `pure_forget_invariance` | #392 | 対象外（名前付きの内部機能） | #392 のAIが持つ機能・設定。研究presetとして残す |
| 116 | `pure_forgotten_consensus` | #392 | 対象外（名前付きの内部機能） | #392 のAIが持つ機能・設定。研究presetとして残す |
| 117 | `pure_forward_king_corridor` | #342 | 対象外（名前付きの内部機能） | #342 のAIが持つ機能・設定。研究presetとして残す |
| 118 | `pure_future_event_detector` | #387 | 対象外（名前付きの内部機能） | #387 のAIが持つ機能・設定。研究presetとして残す |
| 119 | `pure_future_event_predictor` | #371 | 対象外（名前付きの内部機能） | #371 のAIが持つ機能・設定。研究presetとして残す |
| 120 | `pure_ga_blend_crossover` | #393 | 対象外（名前付きの内部機能） | #393 のAIが持つ機能・設定。研究presetとして残す |
| 121 | `pure_ga_elitism` | #393 | 対象外（名前付きの内部機能） | #393 のAIが持つ機能・設定。研究presetとして残す |
| 122 | `pure_ga_eval_weights` | #393 | 対象外（名前付きの内部機能） | #393 のAIが持つ機能・設定。研究presetとして残す |
| 123 | `pure_ga_gaussian_mutation` | #393 | 対象外（名前付きの内部機能） | #393 のAIが持つ機能・設定。研究presetとして残す |
| 124 | `pure_ga_roulette` | #393 | 対象外（名前付きの内部機能） | #393 のAIが持つ機能・設定。研究presetとして残す |
| 125 | `pure_ga_tournament` | #393 | 対象外（名前付きの内部機能） | #393 のAIが持つ機能・設定。研究presetとして残す |
| 126 | `pure_ga_uniform_crossover` | #393 | 対象外（名前付きの内部機能） | #393 のAIが持つ機能・設定。研究presetとして残す |
| 127 | `pure_genetic_programming_evaluator` | #319 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 128 | `pure_ghost_intrinsic_only` | #401 | 対象外（名前付きの内部機能） | #401 のAIが持つ機能・設定。研究presetとして残す |
| 129 | `pure_ghost_module` | #401 | 対象外（名前付きの内部機能） | #401 のAIが持つ機能・設定。研究presetとして残す |
| 130 | `pure_ghostnet_guided_search` | #401 | 対象外（名前付きの内部機能） | #401 のAIが持つ機能・設定。研究presetとして残す |
| 131 | `pure_ghostnet_policy` | #401 | 対象外（名前付きの内部機能） | #401 のAIが持つ機能・設定。研究presetとして残す |
| 132 | `pure_ghostnet_value` | #401 | 対象外（名前付きの内部機能） | #401 のAIが持つ機能・設定。研究presetとして残す |
| 133 | `pure_giant_neural_evaluator` | #320 | 対象外（名前付きの内部機能） | #320 のAIが持つ機能・設定。研究presetとして残す |
| 134 | `pure_global_move_pattern` | #346 | 対象外（名前付きの内部機能） | #346 のAIが持つ機能・設定。研究presetとして残す |
| 135 | `pure_golden_novelty_filter` | #350 | 対象外（名前付きの内部機能） | #350 のAIが持つ機能・設定。研究presetとして残す |
| 136 | `pure_graph_guided_search` | #403 | 対象外（名前付きの内部機能） | #403 のAIが持つ機能・設定。研究presetとして残す |
| 137 | `pure_graph_policy_value` | #403 | 対象外（名前付きの内部機能） | #403 のAIが持つ機能・設定。研究presetとして残す |
| 138 | `pure_hakoiri_musume_book` | #340 | 対象外（名前付きの内部機能） | #340 のAIが持つ機能・設定。研究presetとして残す |
| 139 | `pure_hash_bfs` | #416 | 統合 | `pure_breadth_search` の設定・実装差（代表も通常リーグ外） |
| 140 | `pure_hierarchical_index_backoff` | #346 | 対象外（名前付きの内部機能） | #346 のAIが持つ機能・設定。研究presetとして残す |
| 141 | `pure_hierarchical_minor_backoff` | #351 | 対象外（名前付きの内部機能） | #351 のAIが持つ機能・設定。研究presetとして残す |
| 142 | `pure_hierarchical_plan` | #375 | 対象外（名前付きの内部機能） | #375 のAIが持つ機能・設定。研究presetとして残す |
| 143 | `pure_history_forgetting` | #392 | 対象外（名前付きの内部機能） | #392 のAIが持つ機能・設定。研究presetとして残す |
| 144 | `pure_hp_trigger` | #394 | 対象外（名前付きの内部機能） | #394 のAIが持つ機能・設定。研究presetとして残す |
| 145 | `pure_human_move_policy_lv1` | #361 | 対象外（名前付きの内部機能） | #361 のAIが持つ機能・設定。研究presetとして残す |
| 146 | `pure_human_move_policy_lv2` | #361 | 対象外（名前付きの内部機能） | #361 のAIが持つ機能・設定。研究presetとして残す |
| 147 | `pure_human_move_policy_lv3` | #361 | 対象外（名前付きの内部機能） | #361 のAIが持つ機能・設定。研究presetとして残す |
| 148 | `pure_human_move_policy_lv4` | #361 | 対象外（名前付きの内部機能） | #361 のAIが持つ機能・設定。研究presetとして残す |
| 149 | `pure_human_policy_sampling` | #361 | 対象外（名前付きの内部機能） | #361 のAIが持つ機能・設定。研究presetとして残す |
| 150 | `pure_hybrid_attention_guided_search` | #402 | 対象外（名前付きの内部機能） | #402 のAIが持つ機能・設定。研究presetとして残す |
| 151 | `pure_hybrid_attention_policy_value` | #402 | 対象外（名前付きの内部機能） | #402 のAIが持つ機能・設定。研究presetとして残す |
| 152 | `pure_hypothesis_falsification` | #418 | 対象外（名前付きの内部機能） | #418 のAIが持つ機能・設定。研究presetとして残す |
| 153 | `pure_hypothesis_journal` | #418 | 対象外（名前付きの内部機能） | #418 のAIが持つ機能・設定。研究presetとして残す |
| 154 | `pure_hypothesis_revision` | #418 | 対象外（名前付きの内部機能） | #418 のAIが持つ機能・設定。研究presetとして残す |
| 155 | `pure_hypothesis_testing_player` | #330 | 対象外（名前付きの内部機能） | #330 のAIが持つ機能・設定。研究presetとして残す |
| 156 | `pure_immediate_check_avoidance` | #410 | 対象外（名前付きの内部機能） | #410 のAIが持つ機能・設定。研究presetとして残す |
| 157 | `pure_inaniwa_historical` | #347 | 対象外（名前付きの内部機能） | #347 のAIが持つ機能・設定。研究presetとして残す |
| 158 | `pure_information_gain_search` | #317 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 159 | `pure_insurance_coverage` | #388 | 対象外（名前付きの内部機能） | #388 のAIが持つ機能・設定。研究presetとして残す |
| 160 | `pure_insurance_premium` | #388 | 対象外（名前付きの内部機能） | #388 のAIが持つ機能・設定。研究presetとして残す |
| 161 | `pure_insured_selector` | #388 | 対象外（名前付きの内部機能） | #388 のAIが持つ機能・設定。研究presetとして残す |
| 162 | `pure_interest_cost` | #389 | 対象外（名前付きの内部機能） | #389 のAIが持つ機能・設定。研究presetとして残す |
| 163 | `pure_inverse_frequency_policy` | #350 | 対象外（名前付きの内部機能） | #350 のAIが持つ機能・設定。研究presetとして残す |
| 164 | `pure_inverse_league_frequency` | #351 | 対象外（名前付きの内部機能） | #351 のAIが持つ機能・設定。研究presetとして残す |
| 165 | `pure_js_incremental_eval` | #412 | 統合 | `pure_js_weighted_eval` の設定・実装差（代表も通常リーグ外） |
| 166 | `pure_js_material_eval` | #412 | 対象外（名前付きの内部機能） | #412 のAIが持つ機能・設定。研究presetとして残す |
| 167 | `pure_js_pst_eval` | #412 | 対象外（名前付きの内部機能） | #412 のAIが持つ機能・設定。研究presetとして残す |
| 168 | `pure_js_tiny_mlp` | #412 | 対象外（名前付きの内部機能） | #412 のAIが持つ機能・設定。研究presetとして残す |
| 169 | `pure_js_weighted_eval` | #412 | 対象外（名前付きの内部機能） | #412 のAIが持つ機能・設定。研究presetとして残す |
| 170 | `pure_k_shortest_attack_routes` | #377 | 対象外（名前付きの内部機能） | #377 のAIが持つ機能・設定。研究presetとして残す |
| 171 | `pure_kakugawari_koshikakegin_book` | #349 | 対象外（名前付きの内部機能） | #349 のAIが持つ機能・設定。研究presetとして残す |
| 172 | `pure_kamaitachi_book` | #337 | 対象外（名前付きの内部機能） | #337 のAIが持つ機能・設定。研究presetとして残す |
| 173 | `pure_kamaitachi_territory` | #337 | 対象外（名前付きの内部機能） | #337 のAIが持つ機能・設定。研究presetとして残す |
| 174 | `pure_kani_kani_book` | #341 | 対象外（名前付きの内部機能） | #341 のAIが持つ機能・設定。研究presetとして残す |
| 175 | `pure_kani_kani_territory` | #341 | 対象外（名前付きの内部機能） | #341 のAIが持つ機能・設定。研究presetとして残す |
| 176 | `pure_koshikakegin_attack_gate` | #349 | 対象外（名前付きの内部機能） | #349 のAIが持つ機能・設定。研究presetとして残す |
| 177 | `pure_latent_game_discovery` | #328 #331 | 対象外（名前付きの内部機能） | #331 のAIが持つ機能・設定。研究presetとして残す |
| 178 | `pure_latent_rationale_debate` | #332 #333 | 対象外（名前付きの内部機能） | #333 のAIが持つ機能・設定。研究presetとして残す |
| 179 | `pure_latent_state_delta` | #359 | 対象外（名前付きの内部機能） | #359 のAIが持つ機能・設定。研究presetとして残す |
| 180 | `pure_latent_static` | #360 | 対象外（名前付きの内部機能） | #360 のAIが持つ機能・設定。研究presetとして残す |
| 181 | `pure_latest_opponent_move` | #415 | 対象外（名前付きの内部機能） | #415 のAIが持つ機能・設定。研究presetとして残す |
| 182 | `pure_layered_frontier` | #416 | 統合 | `pure_breadth_search` の設定・実装差（代表も通常リーグ外） |
| 183 | `pure_league_frequency_policy` | #346 | 対象外（名前付きの内部機能） | #346 のAIが持つ機能・設定。研究presetとして残す |
| 184 | `pure_league_memory` | #345 | 対象外（名前付きの内部機能） | #345 のAIが持つ機能・設定。研究presetとして残す |
| 185 | `pure_league_population_policy` | #346 | 対象外（名前付きの内部機能） | #346 のAIが持つ機能・設定。研究presetとして残す |
| 186 | `pure_legality_learning` | #318 | 対象外（名前付きの内部機能） | #318 のAIが持つ機能・設定。研究presetとして残す |
| 187 | `pure_lexicographic_speed` | #343 | 対象外（名前付きの内部機能） | #343 のAIが持つ機能・設定。研究presetとして残す |
| 188 | `pure_library_trained_evaluator` | #406 | 対象外（名前付きの内部機能） | #406 のAIが持つ機能・設定。研究presetとして残す |
| 189 | `pure_library_warmstart` | #406 | 対象外（名前付きの内部機能） | #406 のAIが持つ機能・設定。研究presetとして残す |
| 190 | `pure_loan_approval` | #389 | 対象外（名前付きの内部機能） | #389 のAIが持つ機能・設定。研究presetとして残す |
| 191 | `pure_local_cnn` | #402 | 対象外（名前付きの内部機能） | #402 のAIが持つ機能・設定。研究presetとして残す |
| 192 | `pure_long_win_distance` | #344 | 対象外（名前付きの内部機能） | #344 のAIが持つ機能・設定。研究presetとして残す |
| 193 | `pure_low_structure_defense` | #347 | 対象外（名前付きの内部機能） | #347 のAIが持つ機能・設定。研究presetとして残す |
| 194 | `pure_lr_control_symmetry` | #369 | 対象外（名前付きの内部機能） | #369 のAIが持つ機能・設定。研究presetとして残す |
| 195 | `pure_lr_piece_symmetry` | #369 | 対象外（名前付きの内部機能） | #369 のAIが持つ機能・設定。研究presetとして残す |
| 196 | `pure_lr_shape_symmetry` | #369 | 対象外（名前付きの内部機能） | #369 のAIが持つ機能・設定。研究presetとして残す |
| 197 | `pure_material_debt` | #389 | 対象外（名前付きの内部機能） | #389 のAIが持つ機能・設定。研究presetとして残す |
| 198 | `pure_median_band_k5` | #354 | 統合 | `pure_median_rank_random` の設定・実装差 |
| 199 | `pure_median_rank_random` | #354 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 200 | `pure_median_score_random` | #354 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 201 | `pure_meta_learning` | #317 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 202 | `pure_meta_rule_learning` | #328 | 対象外（将棋に不適用） | ルール発見の研究。将棋は共通Coreが合法手を与える |
| 203 | `pure_min_board_state_delta` | #360 | 対象外（名前付きの内部機能） | #360 のAIが持つ機能・設定。研究presetとして残す |
| 204 | `pure_min_control_map_delta` | #360 | 対象外（名前付きの内部機能） | #360 のAIが持つ機能・設定。研究presetとして残す |
| 205 | `pure_minimax_regret` | #374 | 対象外（名前付きの内部機能） | #374 のAIが持つ機能・設定。研究presetとして残す |
| 206 | `pure_mobilenet_distilled` | #400 | 対象外（名前付きの内部機能） | #400 のAIが持つ機能・設定。研究presetとして残す |
| 207 | `pure_mobilenet_policy` | #400 | 対象外（名前付きの内部機能） | #400 のAIが持つ機能・設定。研究presetとして残す |
| 208 | `pure_mobilenet_search_first` | #400 | 対象外（名前付きの内部機能） | #400 のAIが持つ機能・設定。研究presetとして残す |
| 209 | `pure_mobilenet_value` | #400 | 対象外（名前付きの内部機能） | #400 のAIが持つ機能・設定。研究presetとして残す |
| 210 | `pure_momentum_policy` | #372 | 対象外（名前付きの内部機能） | #372 のAIが持つ機能・設定。研究presetとして残す |
| 211 | `pure_mp_scheduler` | #394 | 対象外（名前付きの内部機能） | #394 のAIが持つ機能・設定。研究presetとして残す |
| 212 | `pure_multisource_attack_route` | #377 | 対象外（名前付きの内部機能） | #377 のAIが持つ機能・設定。研究presetとして残す |
| 213 | `pure_music_model_evaluator` | #362 | 対象外（名前付きの内部機能） | #362 のAIが持つ機能・設定。研究presetとして残す |
| 214 | `pure_music_rollout_search` | #362 | 対象外（名前付きの内部機能） | #362 のAIが持つ機能・設定。研究presetとして残す |
| 215 | `pure_music_rule_evaluator` | #362 | 対象外（名前付きの内部機能） | #362 のAIが持つ機能・設定。研究presetとして残す |
| 216 | `pure_music_score_selector` | #362 | 対象外（名前付きの内部機能） | #362 のAIが持つ機能・設定。研究presetとして残す |
| 217 | `pure_mutation_population` | #391 | 対象外（名前付きの内部機能） | #391 のAIが持つ機能・設定。研究presetとして残す |
| 218 | `pure_new_onigoroshi` | #348 | 対象外（名前付きの内部機能） | #348 のAIが持つ機能・設定。研究presetとして残す |
| 219 | `pure_niche_selection` | #391 | 対象外（名前付きの内部機能） | #391 のAIが持つ機能・設定。研究presetとして残す |
| 220 | `pure_novelty_search` | #317 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 221 | `pure_objection_judge` | #419 | 対象外（名前付きの内部機能） | #419 のAIが持つ機能・設定。研究presetとして残す |
| 222 | `pure_obstacle_cost` | #377 | 対象外（名前付きの内部機能） | #377 のAIが持つ機能・設定。研究presetとして残す |
| 223 | `pure_opening_branch_saturation` | #341 | 対象外（名前付きの内部機能） | #341 のAIが持つ機能・設定。研究presetとして残す |
| 224 | `pure_opening_specialization_kamaitachi` | #337 | 対象外（名前付きの内部機能） | #337 のAIが持つ機能・設定。研究presetとして残す |
| 225 | `pure_optimal_stopping_move_selector` | #322 | 対象外（名前付きの内部機能） | #322 のAIが持つ機能・設定。研究presetとして残す |
| 226 | `pure_per_opponent_latest` | #415 | 対象外（名前付きの内部機能） | #415 のAIが持つ機能・設定。研究presetとして残す |
| 227 | `pure_persistent_search_cache` | #416 | 対象外（名前付きの内部機能） | #416 のAIが持つ機能・設定。研究presetとして残す |
| 228 | `pure_phase_random` | #207 #352 | 対象外（構成preset） | 乱数系の組み合わせ設定（第7次の判断） |
| 229 | `pure_physics_collision_selector` | #384 | 対象外（部品） | 物理計算の共有backend。単独では着手しない |
| 230 | `pure_physics_gravity_selector` | #384 | 対象外（部品） | 物理計算の共有backend。単独では着手しない |
| 231 | `pure_physics_rigidbody_jolt` | #384 | 対象外（部品） | 物理計算の共有backend。単独では着手しない |
| 232 | `pure_physics_scene_encoder` | #384 | 対象外（部品） | 物理計算の共有backend。単独では着手しない |
| 233 | `pure_physics_seismic` | #390 | 対象外（名前付きの内部機能） | #390 のAIが持つ機能・設定。研究presetとして残す |
| 234 | `pure_piece_population_maximizer` | #325 | 対象外（名前付きの内部機能） | #325 のAIが持つ機能・設定。研究presetとして残す |
| 235 | `pure_plan_commitment` | #375 | 対象外（名前付きの内部機能） | #375 のAIが持つ機能・設定。研究presetとして残す |
| 236 | `pure_plan_consistency` | #375 | 対象外（名前付きの内部機能） | #375 のAIが持つ機能・設定。研究presetとして残す |
| 237 | `pure_plan_revision` | #375 | 対象外（名前付きの内部機能） | #375 のAIが持つ機能・設定。研究presetとして残す |
| 238 | `pure_plan_switch_cost` | #375 | 対象外（名前付きの内部機能） | #375 のAIが持つ機能・設定。研究presetとして残す |
| 239 | `pure_position_complexity_maximizer` | #326 | 対象外（名前付きの内部機能） | #326 のAIが持つ機能・設定。研究presetとして残す |
| 240 | `pure_position_similarity_db` | #345 | 対象外（名前付きの内部機能） | #345 のAIが持つ機能・設定。研究presetとして残す |
| 241 | `pure_prerequisite_extractor` | #387 | 対象外（名前付きの内部機能） | #387 のAIが持つ機能・設定。研究presetとして残す |
| 242 | `pure_present_only_value` | #414 | 対象外（名前付きの内部機能） | #414 のAIが持つ機能・設定。研究presetとして残す |
| 243 | `pure_present_policy` | #414 | 対象外（名前付きの内部機能） | #414 のAIが持つ機能・設定。研究presetとして残す |
| 244 | `pure_prince_check_avoidance` | #410 | 対象外（名前付きの内部機能） | #410 のAIが持つ機能・設定。研究presetとして残す |
| 245 | `pure_program_synthesis_rules` | #328 | 対象外（将棋に不適用） | ルール発見の研究。将棋は共通Coreが合法手を与える |
| 246 | `pure_promoted_activity` | #357 | 対象外（名前付きの内部機能） | #357 のAIが持つ機能・設定。研究presetとして残す |
| 247 | `pure_promotion_chain` | #357 | 対象外（名前付きの内部機能） | #357 のAIが持つ機能・設定。研究presetとして残す |
| 248 | `pure_promotion_corridor` | #357 | 対象外（名前付きの内部機能） | #357 のAIが持つ機能・設定。研究presetとして残す |
| 249 | `pure_promotion_potential` | #357 | 対象外（名前付きの内部機能） | #357 のAIが持つ機能・設定。研究presetとして残す |
| 250 | `pure_promotion_preference` | #357 | 対象外（名前付きの内部機能） | #357 のAIが持つ機能・設定。研究presetとして残す |
| 251 | `pure_pursuit_cost` | #395 | 対象外（名前付きの内部機能） | #395 のAIが持つ機能・設定。研究presetとして残す |
| 252 | `pure_quality_diversity` | #317 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 253 | `pure_quality_judge` | #406 | 対象外（名前付きの内部機能） | #406 のAIが持つ機能・設定。研究presetとして残す |
| 254 | `pure_random_branch_point` | #207 #352 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 255 | `pure_random_evaluator_mix` | #207 #352 | 対象外（構成preset） | 乱数系の組み合わせ設定（第7次の判断） |
| 256 | `pure_random_k_deep_search` | #353 | 対象外（名前付きの内部機能） | #353 のAIが持つ機能・設定。研究presetとして残す |
| 257 | `pure_random_opening_then_strong` | #207 #352 | 対象外（構成preset） | 乱数系の組み合わせ設定（第7次の判断） |
| 258 | `pure_random_order_satisficing` | #358 | 対象外（名前付きの内部機能） | #358 のAIが持つ機能・設定。研究presetとして残す |
| 259 | `pure_random_persona` | #207 #352 | 対象外（構成preset） | 乱数系の組み合わせ設定（第7次の判断） |
| 260 | `pure_random_root_subsampling` | #353 | 統合 | `pure_best_of_random_k` の設定・実装差（代表も通常リーグ外） |
| 261 | `pure_random_search_budget` | #207 #352 | 対象外（構成preset） | 乱数系の組み合わせ設定（第7次の判断） |
| 262 | `pure_rank_sampling` | #207 #352 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 263 | `pure_rare_move_selector` | #350 | 対象外（名前付きの内部機能） | #350 のAIが持つ機能・設定。研究presetとして残す |
| 264 | `pure_recovery_diversity` | #388 | 対象外（名前付きの内部機能） | #388 のAIが持つ機能・設定。研究presetとして残す |
| 265 | `pure_recovery_value` | #388 | 対象外（名前付きの内部機能） | #388 のAIが持つ機能・設定。研究presetとして残す |
| 266 | `pure_recurrent_static_reasoner` | #414 | 対象外（名前付きの内部機能） | #414 のAIが持つ機能・設定。研究presetとして残す |
| 267 | `pure_refutation_map` | #348 | 対象外（名前付きの内部機能） | #348 のAIが持つ機能・設定。研究presetとして残す |
| 268 | `pure_region_forgetting` | #392 | 対象外（名前付きの内部機能） | #392 のAIが持つ機能・設定。研究presetとして残す |
| 269 | `pure_regret_predictor` | #374 | 対象外（名前付きの内部機能） | #374 のAIが持つ機能・設定。研究presetとして残す |
| 270 | `pure_reinforcement_seismic` | #390 | 対象外（名前付きの内部機能） | #390 のAIが持つ機能・設定。研究presetとして残す |
| 271 | `pure_relational_gnn` | #403 | 対象外（名前付きの内部機能） | #403 のAIが持つ機能・設定。研究presetとして残す |
| 272 | `pure_remaining_plies_min` | #405 | 対象外（名前付きの内部機能） | #405 のAIが持つ機能・設定。研究presetとして残す |
| 273 | `pure_repayment_plan` | #389 | 対象外（名前付きの内部機能） | #389 のAIが持つ機能・設定。研究presetとして残す |
| 274 | `pure_repetition_graph` | #356 | 対象外（名前付きの内部機能） | #356 のAIが持つ機能・設定。研究presetとして残す |
| 275 | `pure_repetition_seeking` | #356 | 対象外（名前付きの内部機能） | #356 のAIが持つ機能・設定。研究presetとして残す |
| 276 | `pure_research_frontier` | #349 | 対象外（名前付きの内部機能） | #349 のAIが持つ機能・設定。研究presetとして残す |
| 277 | `pure_resnet_guided_search` | #397 | 対象外（名前付きの内部機能） | #397 のAIが持つ機能・設定。研究presetとして残す |
| 278 | `pure_resnet_policy` | #397 | 対象外（名前付きの内部機能） | #397 のAIが持つ機能・設定。研究presetとして残す |
| 279 | `pure_resnet_policy_value` | #397 | 対象外（名前付きの内部機能） | #397 のAIが持つ機能・設定。研究presetとして残す |
| 280 | `pure_resnet_raw_player` | #397 | 対象外（名前付きの内部機能） | #397 のAIが持つ機能・設定。研究presetとして残す |
| 281 | `pure_resnet_value` | #397 | 対象外（名前付きの内部機能） | #397 のAIが持つ機能・設定。研究presetとして残す |
| 282 | `pure_robust_foreshadow` | #371 | 対象外（名前付きの内部機能） | #371 のAIが持つ機能・設定。研究presetとして残す |
| 283 | `pure_rom_selector` | #395 | 対象外（名前付きの内部機能） | #395 のAIが持つ機能・設定。研究presetとして残す |
| 284 | `pure_route_gain_selector` | #377 | 対象外（名前付きの内部機能） | #377 のAIが持つ機能・設定。研究presetとして残す |
| 285 | `pure_rule_belief_planner` | #328 #330 | 対象外（名前付きの内部機能） | #330 のAIが持つ機能・設定。研究presetとして残す |
| 286 | `pure_safe_complexity_selector` | #326 | 対象外（名前付きの内部機能） | #326 のAIが持つ機能・設定。研究presetとして残す |
| 287 | `pure_safe_delay` | #344 | 対象外（名前付きの内部機能） | #344 のAIが持つ機能・設定。研究presetとして残す |
| 288 | `pure_safe_hit` | #395 | 対象外（名前付きの内部機能） | #395 のAIが持つ機能・設定。研究presetとして残す |
| 289 | `pure_safety_freedom_tradeoff` | #340 | 対象外（名前付きの内部機能） | #340 のAIが持つ機能・設定。研究presetとして残す |
| 290 | `pure_scariest_response` | #376 | 対象外（名前付きの内部機能） | #376 のAIが持つ機能・設定。研究presetとして残す |
| 291 | `pure_scenario_regret` | #374 | 対象外（名前付きの内部機能） | #374 のAIが持つ機能・設定。研究presetとして残す |
| 292 | `pure_search_detail_forgetting` | #392 | 対象外（名前付きの内部機能） | #392 のAIが持つ機能・設定。研究presetとして残す |
| 293 | `pure_search_library` | #406 | 対象外（名前付きの内部機能） | #406 のAIが持つ機能・設定。研究presetとして残す |
| 294 | `pure_seismic_probe` | #390 | 対象外（名前付きの内部機能） | #390 のAIが持つ機能・設定。研究presetとして残す |
| 295 | `pure_self_complexity_minimizer` | #327 | 対象外（名前付きの内部機能） | #327 のAIが持つ機能・設定。研究presetとして残す |
| 296 | `pure_sente_win_gote_draw` | #356 | 対象外（名前付きの内部機能） | #356 のAIが持つ機能・設定。研究presetとして残す |
| 297 | `pure_sequential_accept_reject` | #322 | 対象外（名前付きの内部機能） | #322 のAIが持つ機能・設定。研究presetとして残す |
| 298 | `pure_shared_dependency_breaker` | #387 | 対象外（名前付きの内部機能） | #387 のAIが持つ機能・設定。研究presetとして残す |
| 299 | `pure_shogi_sonification` | #362 | 対象外（名前付きの内部機能） | #362 のAIが持つ機能・設定。研究presetとして残す |
| 300 | `pure_side_conditional_objective` | #356 | 対象外（名前付きの内部機能） | #356 のAIが持つ機能・設定。研究presetとして残す |
| 301 | `pure_skill_check_reasoner` | #335 | 対象外（名前付きの内部機能） | #335 のAIが持つ機能・設定。研究presetとして残す |
| 302 | `pure_skill_deep_search` | #394 | 対象外（名前付きの内部機能） | #394 のAIが持つ機能・設定。研究presetとして残す |
| 303 | `pure_skill_re_evaluate` | #394 | 対象外（名前付きの内部機能） | #394 のAIが持つ機能・設定。研究presetとして残す |
| 304 | `pure_skill_tactical_emergency` | #394 | 対象外（名前付きの内部機能） | #394 のAIが持つ機能・設定。研究presetとして残す |
| 305 | `pure_skill_wide_scan` | #394 | 対象外（名前付きの内部機能） | #394 のAIが持つ機能・設定。研究presetとして残す |
| 306 | `pure_slugfest_avoidance` | #395 | 対象外（名前付きの内部機能） | #395 のAIが持つ機能・設定。研究presetとして残す |
| 307 | `pure_softmax_move_sampling` | #207 #352 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 308 | `pure_square_gated_fusion` | #404 | 対象外（名前付きの内部機能） | #404 のAIが持つ機能・設定。研究presetとして残す |
| 309 | `pure_static_convergence` | #414 | 対象外（名前付きの内部機能） | #414 のAIが持つ機能・設定。研究presetとして残す |
| 310 | `pure_static_graph_reasoner` | #414 | 対象外（名前付きの内部機能） | #414 のAIが持つ機能・設定。研究presetとして残す |
| 311 | `pure_static_horizon` | #360 | 対象外（名前付きの内部機能） | #360 のAIが持つ機能・設定。研究presetとして残す |
| 312 | `pure_static_position` | #360 | 統合 | `pure_min_board_state_delta` の設定・実装差（代表も通常リーグ外） |
| 313 | `pure_stillness_basin` | #360 | 対象外（名前付きの内部機能） | #360 のAIが持つ機能・設定。研究presetとして残す |
| 314 | `pure_stochastic_cognitive_access` | #335 | 対象外（名前付きの内部機能） | #335 のAIが持つ機能・設定。研究presetとして残す |
| 315 | `pure_strategic_coherence` | #375 | 対象外（名前付きの内部機能） | #375 のAIが持つ機能・設定。研究presetとして残す |
| 316 | `pure_strategy_hypothesis` | #418 | 対象外（名前付きの内部機能） | #418 のAIが持つ機能・設定。研究presetとして残す |
| 317 | `pure_strong_judge_median_band` | #354 | 統合 | `pure_median_rank_random` の設定・実装差 |
| 318 | `pure_structural_sensitivity` | #390 | 対象外（名前付きの内部機能） | #390 のAIが持つ機能・設定。研究presetとして残す |
| 319 | `pure_subway_rook_book` | #338 | 対象外（名前付きの内部機能） | #338 のAIが持つ機能・設定。研究presetとして残す |
| 320 | `pure_subway_route_planner` | #338 | 対象外（名前付きの内部機能） | #338 のAIが持つ機能・設定。研究presetとして残す |
| 321 | `pure_subway_territory` | #338 | 対象外（名前付きの内部機能） | #338 のAIが持つ機能・設定。研究presetとして残す |
| 322 | `pure_successor_features_gpi` | #317 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 323 | `pure_superstition_bias` | #372 | 対象外（名前付きの内部機能） | #372 のAIが持つ機能・設定。研究presetとして残す |
| 324 | `pure_survival_horizon` | #343 | 対象外（名前付きの内部機能） | #343 のAIが持つ機能・設定。研究presetとして残す |
| 325 | `pure_symbiosis_credit` | #391 | 対象外（名前付きの内部機能） | #391 のAIが持つ機能・設定。研究presetとして残す |
| 326 | `pure_symbolic_evaluation` | #319 | 統合 | `pure_genetic_programming_evaluator` の設定・実装差 |
| 327 | `pure_symmetry_repair` | #369 | 対象外（名前付きの内部機能） | #369 のAIが持つ機能・設定。研究presetとして残す |
| 328 | `pure_symmetry_trajectory` | #369 | 対象外（名前付きの内部機能） | #369 のAIが持つ機能・設定。研究presetとして残す |
| 329 | `pure_target_image_similarity` | #370 | 対象外（名前付きの内部機能） | #370 のAIが持つ機能・設定。研究presetとして残す |
| 330 | `pure_targeted_reevaluation` | #419 | 対象外（名前付きの内部機能） | #419 のAIが持つ機能・設定。研究presetとして残す |
| 331 | `pure_tempo_geometry` | #349 | 対象外（名前付きの内部機能） | #349 のAIが持つ機能・設定。研究presetとして残す |
| 332 | `pure_terminal_density` | #405 | 対象外（名前付きの内部機能） | #405 のAIが持つ機能・設定。研究presetとして残す |
| 333 | `pure_termination_probability` | #405 | 対象外（名前付きの内部機能） | #405 のAIが持つ機能・設定。研究presetとして残す |
| 334 | `pure_threshold_proving_search` | #358 | 対象外（名前付きの内部機能） | #358 のAIが持つ機能・設定。研究presetとして残す |
| 335 | `pure_topk_random` | #207 #352 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 336 | `pure_trajectory_transformer` | #317 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 337 | `pure_trap_soundness_tradeoff` | #348 | 対象外（名前付きの内部機能） | #348 のAIが持つ機能・設定。研究presetとして残す |
| 338 | `pure_trend_game_commit` | #415 | 統合 | `pure_latest_opponent_move` の設定・実装差（代表も通常リーグ外） |
| 339 | `pure_trend_live_write` | #415 | 統合 | `pure_latest_opponent_move` の設定・実装差（代表も通常リーグ外） |
| 340 | `pure_turning_point_detector` | #372 | 対象外（名前付きの内部機能） | #372 のAIが持つ機能・設定。研究presetとして残す |
| 341 | `pure_uncertainty_random` | #207 #352 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 342 | `pure_uniform_random` | #207 #352 | 対局個体 | [個別設計](PURE_REFERENCE_AI_METHODS.md) |
| 343 | `pure_uninsured_tail` | #388 | 対象外（名前付きの内部機能） | #388 のAIが持つ機能・設定。研究presetとして残す |
| 344 | `pure_unknown_fear` | #376 | 対象外（名前付きの内部機能） | #376 のAIが持つ機能・設定。研究presetとして残す |
| 345 | `pure_waiting_move_economy` | #347 | 対象外（名前付きの内部機能） | #347 のAIが持つ機能・設定。研究presetとして残す |
| 346 | `pure_waiting_move_graph` | #349 | 対象外（名前付きの内部機能） | #349 のAIが持つ機能・設定。研究presetとして残す |
| 347 | `pure_weighted_bfs_root` | #416 | 対象外（名前付きの内部機能） | #416 のAIが持つ機能・設定。研究presetとして残す |
| 348 | `pure_weighted_league_vote` | #345 | 対象外（名前付きの内部機能） | #345 のAIが持つ機能・設定。研究presetとして残す |
| 349 | `pure_win_distance_value` | #343 | 対象外（名前付きの内部機能） | #343 のAIが持つ機能・設定。研究presetとして残す |
| 350 | `pure_worker_explainer_critic` | #332 #333 | 対象外（名前付きの内部機能） | #333 のAIが持つ機能・設定。研究presetとして残す |
| 351 | `pure_world_model_rule_learning` | #331 | 対象外（名前付きの内部機能） | #331 のAIが持つ機能・設定。研究presetとして残す |
| 352 | `pure_zero_count_edge_miner` | #351 | 対象外（名前付きの内部機能） | #351 のAIが持つ機能・設定。研究presetとして残す |
| 353 | `pure_zero_threshold_accept` | #358 | 統合 | `pure_first_nonnegative` の設定・実装差（代表も通常リーグ外） |
