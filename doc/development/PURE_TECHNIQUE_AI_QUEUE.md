# 名前なし手法単体AI（Tomiya pure）の構築キュー

- 状態: 現行
- 最終確認日: 2026-12-18

## 要約

名前なしで、1つの標準手法や学習則を基準個体として単独のAIにする候補を一覧にします。候補は [#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473) の台帳（第6次〜第9次の確定候補）に従い、59件です。名前は「Tomiya pure \<手法名> AI」とし、内部の識別子は `pure_<手法>` とします。

この59件は、名前付きAI・既存設計との重複照合（#473 の「保留・統合」の規則）の前の数です。重複照合で統合・除外が決まるまで、件数は変わることがあります。

各 AI は [AI構築キュー](AI_BUILD_QUEUE.md) の規則に従って作ります。設計書にある項目を、コストを理由に省きません。

重複照合の結果、`pure_supervised_policy` は `pure_policy` に統合し、確定は58体です。下の表は照合前の59件です。詳細は [名前なしAIの対応台帳](PURE_REFERENCE_AI_COVERAGE.md) を見てください。

## 第6次 維持13件（既存設計と照合して残す）

| 識別子                                  | 名前（提案）                                       |
| ------------------------------------ | -------------------------------------------- |
| `pure_continual_learning`            | Tomiya pure continual learning AI            |
| `pure_decision_transformer`          | Tomiya pure decision transformer AI          |
| `pure_trajectory_transformer`        | Tomiya pure trajectory transformer AI        |
| `pure_episodic_memory`               | Tomiya pure episodic memory AI               |
| `pure_information_gain_search`       | Tomiya pure information gain search AI       |
| `pure_meta_learning`                 | Tomiya pure meta learning AI                 |
| `pure_novelty_search`                | Tomiya pure novelty search AI                |
| `pure_quality_diversity`             | Tomiya pure quality diversity AI             |
| `pure_successor_features_gpi`        | Tomiya pure successor features gpi AI        |
| `pure_uniform_random`                | Tomiya pure uniform random AI                |
| `pure_softmax_move_sampling`         | Tomiya pure softmax move sampling AI         |
| `pure_epsilon_greedy`                | Tomiya pure epsilon greedy AI                |
| `pure_genetic_programming_evaluator` | Tomiya pure genetic programming evaluator AI |

## 第6次 追加照合24件（標準手法の基準個体）

| 識別子                        | 名前（提案）                             |
| -------------------------- | ---------------------------------- |
| `pure_minimax`             | Tomiya pure minimax AI             |
| `pure_alpha_beta`          | Tomiya pure alpha beta AI          |
| `pure_mcts_uct`            | Tomiya pure mcts uct AI            |
| `pure_mcts_puct`           | Tomiya pure mcts puct AI           |
| `pure_proof_number_search` | Tomiya pure proof number search AI |
| `pure_evaluation`          | Tomiya pure evaluation AI          |
| `pure_policy`              | Tomiya pure policy AI              |
| `pure_value`               | Tomiya pure value AI               |
| `pure_policy_value`        | Tomiya pure policy value AI        |
| `pure_tree`                | Tomiya pure tree AI                |
| `pure_random_avoid`        | Tomiya pure random avoid AI        |
| `pure_td_lambda`           | Tomiya pure td lambda AI           |
| `pure_q_learning`          | Tomiya pure q learning AI          |
| `pure_sarsa`               | Tomiya pure sarsa AI               |
| `pure_dqn`                 | Tomiya pure dqn AI                 |
| `pure_reinforce`           | Tomiya pure reinforce AI           |
| `pure_actor_critic`        | Tomiya pure actor critic AI        |
| `pure_ppo`                 | Tomiya pure ppo AI                 |
| `pure_supervised_policy`   | Tomiya pure supervised policy AI   |
| `pure_cfr`                 | Tomiya pure cfr AI                 |
| `pure_muzero`              | Tomiya pure muzero AI              |
| `pure_alphazero`           | Tomiya pure alphazero AI           |
| `pure_expert_iteration`    | Tomiya pure expert iteration AI    |
| `pure_nnue`                | Tomiya pure nnue AI                |

## 第7次 復活6件（名前なしにふさわしい機械的手法）

| 識別子                        | 名前（提案）                             |
| -------------------------- | ---------------------------------- |
| `pure_median_rank_random`  | Tomiya pure median rank random AI  |
| `pure_median_score_random` | Tomiya pure median score random AI |
| `pure_topk_random`         | Tomiya pure topk random AI         |
| `pure_rank_sampling`       | Tomiya pure rank sampling AI       |
| `pure_uncertainty_random`  | Tomiya pure uncertainty random AI  |
| `pure_random_branch_point` | Tomiya pure random branch point AI |

## 第8次 不足標準手法の第1バッチ8件

| 識別子                      | 名前（提案）                           |
| ------------------------ | -------------------------------- |
| `pure_beam_search`       | Tomiya pure beam search AI       |
| `pure_flat_monte_carlo`  | Tomiya pure flat monte carlo AI  |
| `pure_decision_tree`     | Tomiya pure decision tree AI     |
| `pure_random_forest`     | Tomiya pure random forest AI     |
| `pure_gradient_boosting` | Tomiya pure gradient boosting AI |
| `pure_svm`               | Tomiya pure svm AI               |
| `pure_knn`               | Tomiya pure knn AI               |
| `pure_naive_bayes`       | Tomiya pure naive bayes AI       |

## 第9次 独立探索・最適化・確率選択の第2バッチ8件

| 識別子                         | 名前（提案）                              |
| --------------------------- | ----------------------------------- |
| `pure_best_first_search`    | Tomiya pure best first search AI    |
| `pure_ssstar`               | Tomiya pure ssstar AI               |
| `pure_simulated_annealing`  | Tomiya pure simulated annealing AI  |
| `pure_tabu_search`          | Tomiya pure tabu search AI          |
| `pure_cma_es`               | Tomiya pure cma es AI               |
| `pure_cross_entropy_method` | Tomiya pure cross entropy method AI |
| `pure_thompson_sampling`    | Tomiya pure thompson sampling AI    |
| `pure_exp3`                 | Tomiya pure exp3 AI                 |

## 判断に残すもの

#473 の「保留・統合」: Negamax は Minimax の等価実装、PVS / NegaScout は Alpha-Beta の preset として、別の候補にしません。Expectimax は確率モデルを明示する実験に限ります。

## 関連

- [#473 名前なしPure / Reference AI全候補の個別設計](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473)
- [AI構築キュー（名前付きAI）](AI_BUILD_QUEUE.md)
