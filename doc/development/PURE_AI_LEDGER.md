# 名前なし Pure AI の全候補判定台帳（#473）

- 目的: [#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473) の全候補に、既存設計か対象外理由を対応させ、重複排除後の名前なしAIの総数と一覧を確定します。
- 状態: 現行（承認前）
- 最終確認日: 2026-12-28

## 要約

名前なし Pure AI の常設の基準個体は **59件** です。#473 の 452 項目（研究手法 75、候補ID 353、追加照合 24）は、すべて判定しました。判定の正本は [pure_ai_ledger.tsv](pure_ai_ledger.tsv) です。`python3 tools/check_pure_ledger.py` が件数と対応関係を検査します。

59件の内訳は、追加照合 24件、353件の台帳に残る 19件（第6次の維持 13件と第7次の復活 6件）、#474〜#489 の 16件です。353件の台帳の判定は、出典と ID の単位です。名前付き AI の着手契約との本文照合はしていません。照合で差が見つかった場合は、その行を直します（#473）。

## 判定の区分と件数

列は `group`、`key`、`source`、`verdict`、`target`、`reason` です。

| 判定 | 意味 | 353件台帳 | 研究 #219〜#293 | 追加照合24件 |
| --- | --- | --- | --- | --- |
| `standing` | 常設の基準個体。対象は個体の識別子 | 19 | 14 | 24 |
| `merged` | 代表の識別子へ統合。対象は代表 | 11 | 0 | 0 |
| `named` | 名前付き公式AIが代表。対象は Issue | 311 | 1 | 0 |
| `preset` | 基準個体の設定。対象は個体の識別子 | 5 | 11 | 0 |
| `learning` | 学習専用の手法。対象は比較個体の推論側(通常リーグに常設しない) | 0 | 11 | 0 |
| `component` | 部品。対象は使い先の識別子または Issue | 4 | 13 | 0 |
| `research` | 研究基盤・運用・診断で着手器ではない。対象は扱う Issue | 3 | 19 | 0 |
| `not_shogi` | 将棋に適用しない | 0 | 6 | 0 |
| 合計 | | 353 | 75 | 24 |

## 仕様が割れた点と決定

| 論点 | 比べた案 | 決定と理由 |
| --- | --- | --- |
| 第5次〜第7次の判定の食い違い | 後の整理を優先する。第5次を使う | 後の整理を優先します。第6次が第5次を置換し、第7次が第6次を訂正すると本文にあるためです。 |
| 名前付きで代替する候補（第3次は「代替確定前」） | 全部残す。名前付きを代表にする | 代表にします。第5次の全件判定と第6次の「名前付きが代表する場合は除外」に沿います。比較用の preset は残せます。 |
| 幅優先探索（`pure_breadth_search`）の扱い | 標準手法として追加する。#416 を代表にする | 追加しません。固定深さの幅優先ミニマックスは `pure_minimax` と同じ結果になる等価実装で、複合の独自部分は #416 が持ちます。 |
| 研究手法のうち学習だけの手法 | 個体を常設する。推論側の比較個体と学習 preset にする | 後者です。#317 は標準推論と組み合わせた比較個体を求めます。常設にすると同じ推論の個体が増えます。 |
| 個別 Issue の新規作成 | 43件を Issue にする。文書の表を個別設計にする | 後者です。共通契約が同じ 43件を Issue に分けると重複します。GitHub への起票が必要になった場合は主担当が行います（#493）。 |

## Registry の共通の決定

[43候補の実装着手仕様](PURE_43_CANDIDATE_SPEC.md) で未決定だった項目を、次に決めます。

- `family` は識別子と同じです。
- `kind` は、学習済みモデルを使う個体を `experimental`、それ以外を `classical` にします。`external` は使いません。
- `layer` は、探索しない個体を `raw`、探索と評価をつなぐ個体を `integrated` にします。`full` は使いません。
- `model_id` は、学習型が固定 checkpoint の ID と version、手作り評価を使う非学習型が評価器の ID と version です。評価器も使わない個体は `none` と `0` にします。Registry が空文字を拒否するためです。
- `orchestrator_config_hash` は、単独の AI では空の設定 `{}` の SHA-256（`sha256:44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a`）にします。

## 59件の個別設計

この表は、[43候補の実装着手仕様](PURE_43_CANDIDATE_SPEC.md) と [参照設計](PURE_REFERENCE_AI_DESIGN.md) を補う、目的、学習、比較対象、Registry の列です。着手アルゴリズムは「着手仕様」の列の文書に従います。次の項目は全個体に共通です。

- 入力は Core の局面と `SearchRequest`、出力は合法な着手と停止理由です。
- 合法性、終局、千日手の判定は Core の関数を使います。合法手違反はゼロにします。
- 予算は `SearchLimits` の時間、node、深さです。比較は同じ予算で行います。
- 評価は先後ペア対局の勝率、悪手率、p95 着手時間、メモリ、手法固有の探索数または予測誤差です。
- 完了条件は、固定 seed の再現、合法手違反ゼロ、Registry ID の一致、リーグ登録と対局試験です。

「評価器」は評価器の ID、`checkpoint` は固定 checkpoint の ID、`none` はモデルなしを表します。

| 識別子 | 目的 | 学習 | 比較対象 | layer | kind | model_id | 着手仕様 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `pure_minimax` | 枝刈りなしの全幅探索の基準値を与える | なし | `pure_alpha_beta`、`pure_evaluation` | integrated | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_alpha_beta` | 同じ結果を少ないnodeで得る枝刈りの効果を測る | なし | `pure_minimax` | integrated | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_mcts_uct` | 学習なしのrollout探索の基準を与える | なし | `pure_flat_monte_carlo`、`pure_mcts_puct` | integrated | classical | none | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_mcts_puct` | 固定priorがUCTに加える差を測る | 固定PVの教師あり学習 | `pure_mcts_uct`、`pure_policy_value` | integrated | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_proof_number_search` | 詰み命題の証明探索の基準を与える | なし | `pure_alpha_beta` | integrated | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_evaluation` | 探索なしの手作り評価の基準を与える | なし | `pure_uniform_random`、`pure_value` | raw | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_policy` | 方策だけで指す強さを測る | 棋譜の着手分類 | `pure_value`、`pure_policy_value` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_value` | 後継局面の価値だけで指す強さを測る | 対局結果の回帰 | `pure_policy`、`pure_evaluation` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_policy_value` | PVを併用する効果を探索なしで測る | 着手分類と結果回帰の同時学習 | `pure_policy`、`pure_value` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_tree` | 永続木の統計だけで指す効果を測る | 対局結果をnode統計へ加算 | `pure_mcts_uct` | integrated | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_random_avoid` | 悪手を除くだけのランダムの強さを測る | なし | `pure_uniform_random` | raw | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_td_lambda` | TD誤差による価値学習の基準を与える | 自己対局のTD(lambda) | `pure_value`、`pure_q_learning` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_q_learning` | off-policy行動価値学習の基準を与える | 自己対局のQ学習 | `pure_sarsa`、`pure_dqn` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_sarsa` | on-policy行動価値学習の基準を与える | 自己対局のSARSA | `pure_q_learning` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_dqn` | 深層Qの基準を与える | replayとtarget networkによるDQN | `pure_q_learning` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_reinforce` | 方策勾配の最小構成の基準を与える | 自己対局のMonte Carlo方策勾配 | `pure_actor_critic`、`pure_policy` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_actor_critic` | criticが分散を減らす効果を測る | advantage actor critic | `pure_reinforce`、`pure_ppo` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_ppo` | clip付き方策更新の安定性を測る | 自己対局のPPO | `pure_actor_critic` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_supervised_policy` | 棋譜模倣だけで得られる強さを測る | 教師着手の交差entropy | `pure_policy`、`pure_reinforce` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_cfr` | regret更新が将棋の抽象化でどこまで働くかを測る | 抽象化局面の反復regret更新 | `pure_minimax`、`pure_uniform_random` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_muzero` | 学習した遷移で探索する差を測る | 潜在遷移・報酬・PVのunroll学習 | `pure_alphazero` | integrated | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_alphazero` | 自己対局PVとMCTSの反復の基準を与える | 自己対局の訪問分布と結果 | `pure_mcts_puct`、`pure_expert_iteration` | integrated | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_expert_iteration` | 探索教師を蒸留する反復の効果を測る | 探索教師からの模倣と世代交代 | `pure_alphazero`、`pure_supervised_policy` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_nnue` | 差分更新評価を探索へ入れる効果を測る | 固定教師への評価回帰 | `pure_alpha_beta` | integrated | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_continual_learning` | 継続学習で忘却を抑える効果を測る | 時系列batchとreplay | `pure_policy_value` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_decision_transformer` | 収益条件付き系列方策を測る | オフライン棋譜の系列学習 | `pure_supervised_policy` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_trajectory_transformer` | 軌跡生成で計画する効果を測る | オフライン軌跡の自己回帰学習 | `pure_decision_transformer` | integrated | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_episodic_memory` | 類似局面の記憶検索の効果を測る | 対局結果と埋込の蓄積 | `pure_knn`、`pure_policy_value` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_information_gain_search` | 不確実性削減を優先する探索を測る | 固定checkpoint(探索中は不変) | `pure_alpha_beta`、`pure_mcts_uct` | integrated | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_meta_learning` | 少数対局での適応の効果を測る | support/queryのmeta学習 | `pure_supervised_policy` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_novelty_search` | 勝敗に依らない新規性目的の効果を測る | 行動記述子archiveによる進化 | `pure_cma_es`、`pure_quality_diversity` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_quality_diversity` | 品質と多様性を同時に残す効果を測る | 記述子binごとのelite進化 | `pure_novelty_search` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_successor_features_gpi` | 価値分解と方策改善の再利用性を測る | successor featuresの学習 | `pure_q_learning` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_uniform_random` | 下限の無条件ランダム基準を与える | なし | `pure_random_avoid` | raw | classical | none | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_softmax_move_sampling` | 評価差に比例する確率選択を測る | なし | `pure_epsilon_greedy`、`pure_evaluation` | raw | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_epsilon_greedy` | 活用と一様探索の混合を測る | なし | `pure_softmax_move_sampling` | raw | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_genetic_programming_evaluator` | 式の構造進化で得る評価を測る | 型付きASTの進化 | `pure_evaluation`、`pure_cma_es` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_median_rank_random` | 順位中央値帯のデータ分布を作る | なし | `pure_median_score_random`、`pure_topk_random` | raw | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_median_score_random` | 評価値中央値帯のデータ分布を作る | なし | `pure_median_rank_random` | raw | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_topk_random` | 上位K手一様の分布を作る | なし | `pure_rank_sampling`、`pure_evaluation` | raw | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_rank_sampling` | 順位だけに依存する分布を作る | なし | `pure_softmax_move_sampling` | raw | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_uncertainty_random` | 不確実性に比例する分布を作る | 固定ensemble(推論中は不変) | `pure_uniform_random` | raw | experimental | checkpoint | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_random_branch_point` | 探索内分岐点でのランダム化を測る | なし | `pure_alpha_beta`、`pure_uniform_random` | integrated | classical | 評価器 | [43候補仕様](PURE_43_CANDIDATE_SPEC.md) |
| `pure_beam_search` | 参照設計の目的節のとおり、手法単体の性能を測る | なし | `pure_best_first_search`、`pure_alpha_beta` | integrated | classical | 評価器 | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_flat_monte_carlo` | 参照設計の目的節のとおり、手法単体の性能を測る | なし | `pure_mcts_uct`、`pure_uniform_random` | integrated | classical | none | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_decision_tree` | 参照設計の目的節のとおり、手法単体の性能を測る | 教師あり木学習 | `pure_random_forest`、`pure_evaluation` | raw | experimental | checkpoint | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_random_forest` | 参照設計の目的節のとおり、手法単体の性能を測る | 教師あり木学習 | `pure_decision_tree`、`pure_gradient_boosting` | raw | experimental | checkpoint | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_gradient_boosting` | 参照設計の目的節のとおり、手法単体の性能を測る | 教師あり木学習 | `pure_random_forest` | raw | experimental | checkpoint | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_svm` | 参照設計の目的節のとおり、手法単体の性能を測る | 教師あり分類 | `pure_knn`、`pure_naive_bayes` | raw | experimental | checkpoint | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_knn` | 参照設計の目的節のとおり、手法単体の性能を測る | 棋譜の近傍索引 | `pure_episodic_memory`、`pure_svm` | raw | experimental | checkpoint | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_naive_bayes` | 参照設計の目的節のとおり、手法単体の性能を測る | 教師あり分類 | `pure_svm` | raw | experimental | checkpoint | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_best_first_search` | 参照設計の目的節のとおり、手法単体の性能を測る | なし | `pure_beam_search`、`pure_alpha_beta` | integrated | classical | 評価器 | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_ssstar` | 参照設計の目的節のとおり、手法単体の性能を測る | なし | `pure_alpha_beta` | integrated | classical | 評価器 | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_simulated_annealing` | 参照設計の目的節のとおり、手法単体の性能を測る | なし | `pure_tabu_search`、`pure_alpha_beta` | integrated | classical | 評価器 | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_tabu_search` | 参照設計の目的節のとおり、手法単体の性能を測る | なし | `pure_simulated_annealing` | integrated | classical | 評価器 | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_cma_es` | 参照設計の目的節のとおり、手法単体の性能を測る | CMA-ESで重み最適化 | `pure_cross_entropy_method`、`pure_genetic_programming_evaluator` | raw | experimental | checkpoint | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_cross_entropy_method` | 参照設計の目的節のとおり、手法単体の性能を測る | CEMで重み最適化 | `pure_cma_es` | raw | experimental | checkpoint | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_thompson_sampling` | 参照設計の目的節のとおり、手法単体の性能を測る | 対局内の事後更新のみ | `pure_exp3`、`pure_mcts_uct` | integrated | classical | 評価器 | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |
| `pure_exp3` | 参照設計の目的節のとおり、手法単体の性能を測る | 対局内の重み更新のみ | `pure_thompson_sampling` | integrated | classical | 評価器 | [参照設計](PURE_REFERENCE_AI_DESIGN.md) |

## 未接続の口

- 個体ごとの Engine 実装と Registry 登録は、この台帳の対象外です。Engine と SearchRequest の接続は #217、Strategy と Trainer の共通 I/F は #205 が持ちます。
- 個別 Issue の起票の要否は #493 が持ちます。
- 欠落リストの承認は、[43候補の実装着手仕様](PURE_43_CANDIDATE_SPEC.md) の手順に従います（#493）。
