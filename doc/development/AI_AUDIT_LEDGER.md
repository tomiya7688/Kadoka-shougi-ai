# AI 全件再監査の台帳（#505）

- 目的: [Issue #505](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/505) の対象と、監査済み・未監査を記録します。
- 状態: 監査中。`python3 tools/ai_audit_ledger.py` で生成します。手で編集しません。
- 最終確認日: 2026-12-28
- 関連: [データ生成60参加者の監査](AI_AUDIT_500_DATA_LEAGUE.md)、[Preset の照合](AI_AUDIT_302_PRESET_OVERLAP.md)、[Pure 候補の監査](AI_AUDIT_473_PURE.md)

## 要約

監査済みは、完成形を #505 の項目で文書に書いた対象です。実装や棋力の検証の完了ではありません。

| 対象                                 | 件数  | 監査済み | 未監査 |
| ---------------------------------- | --- | ---- | --- |
| #205 系（カタログの開いている Issue。基盤・ツールを除く） | 216 | 2    | 214 |
| Pure / Reference 候補                | 59  | 30   | 29  |
| #500 データ生成参加者                      | 60  | 60   | 0   |
| #302 技術 Preset の照合                 | 1   | 1    | 0   |

## 範囲の限界

- #205 系は [Issue カタログ](../README.md) の開いている Issue が元です。閉鎖した Issue と、カタログ作成後の Issue は入っていません。未監査の扱いです（#505）。
- カタログの分類には、AI の個体でない Issue も含まれます。監査の時に個体かどうかを確認します（#505）。
- 個別 Issue への反映（GitHub への追記）は、まだ行っていません（#505）。

## Pure / Reference 候補

| 識別子                                  | 状態   |
| ------------------------------------ | ---- |
| `pure_continual_learning`            | 未監査  |
| `pure_decision_transformer`          | 未監査  |
| `pure_trajectory_transformer`        | 未監査  |
| `pure_episodic_memory`               | 未監査  |
| `pure_information_gain_search`       | 未監査  |
| `pure_meta_learning`                 | 未監査  |
| `pure_novelty_search`                | 未監査  |
| `pure_quality_diversity`             | 未監査  |
| `pure_successor_features_gpi`        | 未監査  |
| `pure_uniform_random`                | 未監査  |
| `pure_softmax_move_sampling`         | 未監査  |
| `pure_epsilon_greedy`                | 未監査  |
| `pure_genetic_programming_evaluator` | 未監査  |
| `pure_minimax`                       | 監査済み |
| `pure_alpha_beta`                    | 監査済み |
| `pure_mcts_uct`                      | 監査済み |
| `pure_mcts_puct`                     | 監査済み |
| `pure_proof_number_search`           | 監査済み |
| `pure_evaluation`                    | 監査済み |
| `pure_policy`                        | 監査済み |
| `pure_value`                         | 監査済み |
| `pure_policy_value`                  | 監査済み |
| `pure_tree`                          | 監査済み |
| `pure_random_avoid`                  | 監査済み |
| `pure_td_lambda`                     | 監査済み |
| `pure_q_learning`                    | 監査済み |
| `pure_sarsa`                         | 監査済み |
| `pure_dqn`                           | 監査済み |
| `pure_reinforce`                     | 監査済み |
| `pure_actor_critic`                  | 監査済み |
| `pure_ppo`                           | 監査済み |
| `pure_supervised_policy`             | 監査済み |
| `pure_cfr`                           | 監査済み |
| `pure_muzero`                        | 監査済み |
| `pure_alphazero`                     | 監査済み |
| `pure_expert_iteration`              | 監査済み |
| `pure_nnue`                          | 監査済み |
| `pure_median_rank_random`            | 監査済み |
| `pure_median_score_random`           | 監査済み |
| `pure_topk_random`                   | 監査済み |
| `pure_rank_sampling`                 | 監査済み |
| `pure_uncertainty_random`            | 監査済み |
| `pure_random_branch_point`           | 監査済み |
| `pure_beam_search`                   | 未監査  |
| `pure_flat_monte_carlo`              | 未監査  |
| `pure_decision_tree`                 | 未監査  |
| `pure_random_forest`                 | 未監査  |
| `pure_gradient_boosting`             | 未監査  |
| `pure_svm`                           | 未監査  |
| `pure_knn`                           | 未監査  |
| `pure_naive_bayes`                   | 未監査  |
| `pure_best_first_search`             | 未監査  |
| `pure_ssstar`                        | 未監査  |
| `pure_simulated_annealing`           | 未監査  |
| `pure_tabu_search`                   | 未監査  |
| `pure_cma_es`                        | 未監査  |
| `pure_cross_entropy_method`          | 未監査  |
| `pure_thompson_sampling`             | 未監査  |
| `pure_exp3`                          | 未監査  |

## #205 系の Issue

| Issue | 分類                                                                                                                                                             | 状態   | 題名                                                                             |
| ----- | -------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---- | ------------------------------------------------------------------------------ |
| #15   | 強さ以外                                                                                                                                                           | 未監査  | かたいやつ: Badness / Risk evaluator 共通I/Fを実装する                                     |
| #16   | 強さ                                                                                                                                                             | 未監査  | 賢者メリースライム: コンポーネント統合I/Fと決定論モードを実装する                                            |
| #44   | 強さ                                                                                                                                                             | 未監査  | AI作成ツール: Move Selector共通I/Fを実装する                                               |
| #45   | 強さ                                                                                                                                                             | 未監査  | Tuned Tree: UCT/PUCT交換可能な探索Strategy I/Fを実装する                                   |
| #50   | 強さ                                                                                                                                                             | 未監査  | 公式モデル: Champion / Candidate 評価ゲートを実装する                                         |
| #52   | 強さ以外                                                                                                                                                           | 未監査  | かたいやつ: 悪手ラベル生成器v1を実装する                                                         |
| #53   | 強さ以外                                                                                                                                                           | 未監査  | かたいやつ: n-step collapse blame assignmentを実装する                                   |
| #54   | 強さ以外                                                                                                                                                           | 未監査  | かたいやつ: worst-case / CVaR Risk Search Strategyを実装する                             |
| #55   | 強さ＋別の目的                                                                                                                                                        | 未監査  | 賢者メリースライム: 評価値近似候補Randomizerを実装する                                              |
| #56   | 強さ＋別の目的                                                                                                                                                        | 未監査  | 賢者メリースライム: time / con / inf 推論停止Policyを実装する                                    |
| #57   | 強さ                                                                                                                                                             | 未監査  | 湯のみコウモリ: Path-aware candidate evaluator最小実装を作る                                 |
| #68   | 強さ以外                                                                                                                                                           | 未監査  | Dataset Pool: リーグ多様性Metrics v1を実装する                                            |
| #70   | 強さ以外                                                                                                                                                           | 未監査  | かたいやつ: 専用Dataset Recipeを追加する                                                   |
| #71   | 強さ以外                                                                                                                                                           | 未監査  | かたいやつ: false negative / false positive収集器を実装する                                 |
| #72   | 強さ以外                                                                                                                                                           | 未監査  | かたいやつ: 防御性能Metrics v1を実装する                                                     |
| #73   | 強さ                                                                                                                                                             | 未監査  | 賢者メリースライム: ML / handcrafted evaluation Score Fusionを実装する                       |
| #74   | 強さ                                                                                                                                                             | 未監査  | 賢者メリースライム: Opening Providerを候補生成へ接続する                                          |
| #77   | 強さ以外                                                                                                                                                           | 未監査  | 兄弟プロジェクト: 新規AI手法の横展開Review記録テンプレートを追加する                                        |
| #78   | 強さ以外                                                                                                                                                           | 未監査  | Model Hub: AI Package Trust Level Storeを実装する                                   |
| #80   | 強さ以外                                                                                                                                                           | 未監査  | Model Hub: Security Profile設定保存APIを実装する                                        |
| #81   | 強さ以外                                                                                                                                                           | 未監査  | Model Hub: package詳細へ権限・署名・resource情報を表示する                                     |
| #87   | 強さ以外                                                                                                                                                           | 未監査  | Game UI: 違法手を表示し盤面を変更せず再操作可能にする                                                |
| #90   | 強さ以外                                                                                                                                                           | 未監査  | 主要設計・仕様ドキュメントを日本語正本へ移行する                                                       |
| #91   | 強さ以外                                                                                                                                                           | 未監査  | 開発・Codex向けドキュメントを日本語正本へ移行する                                                    |
| #92   | 強さ以外                                                                                                                                                           | 未監査  | 学習・Dataset・AI作成ツールドキュメントを日本語正本へ移行する                                            |
| #93   | 強さ以外                                                                                                                                                           | 未監査  | AIモデル・各AIファミリー文書を日本語正本へ移行する                                                    |
| #94   | 強さ以外                                                                                                                                                           | 未監査  | Model Hub・AI Package・Security文書を日本語正本へ移行する                                     |
| #95   | 強さ以外                                                                                                                                                           | 未監査  | doc内README・索引・図表説明を日本語正本へ移行する                                                  |
| #96   | 強さ以外                                                                                                                                                           | 未監査  | リリース到達条件を日本語正本として定義する                                                          |
| #97   | 強さ以外                                                                                                                                                           | 未監査  | Game UI: 人間が将棋を1局完了できる基本対局画面を実装する                                              |
| #98   | 強さ以外                                                                                                                                                           | 未監査  | AI作成UI: データ選択からモデル生成までの基本フローを実装する                                              |
| #99   | 強さ以外                                                                                                                                                           | 未監査  | 学習・評価UI: 学習用出力生成とAI仮対戦を実行できる画面を実装する                                            |
| #152  | 強さ以外                                                                                                                                                           | 未監査  | 全配布バイナリと成果物にコード署名・Artifact Attestationを導入する                                    |
| #190  | 強さ                                                                                                                                                             | 未監査  | つめるやつ: 独立した寄せ・必至・詰み特化AIの設計                                                     |
| #191  | 強さ                                                                                                                                                             | 未監査  | つめるやつ: 詰み証明探索の参照実装とdf-pn比較                                                     |
| #192  | 強さ                                                                                                                                                             | 未監査  | つめるやつ: 必至・詰めろ探索の定義と参照実装                                                        |
| #193  | 強さ                                                                                                                                                             | 未監査  | つめるやつ: 寄せ専用評価器と着手選択I/F                                                         |
| #195  | 強さ                                                                                                                                                             | 未監査  | つめるやつ: 攻撃性能Metricsと対局ベンチマーク                                                    |
| #196  | 強さ                                                                                                                                                             | 未監査  | つめるやつ: 独立AIパッケージへの統合と通常対局検証                                                    |
| #197  | 強さ                                                                                                                                                             | 未監査  | 願いの大樹: TreeTrainingBaseModel / TunedTreeModel / Auto Tuning v1 を設計・実装する        |
| #198  | 強さ以外                                                                                                                                                           | 未監査  | かたいやつ: 学習BadMoveEvaluatorと悪手教師データ生成を実装する                                       |
| #199  | 強さ以外                                                                                                                                                           | 未監査  | かたいやつ: Badness / Risk / Collapse のScore Fusionを設計・実装する                         |
| #200  | 強さ以外                                                                                                                                                           | 未監査  | かたいやつ: Full Engineを構成しUSI/AI Packageへ統合する                                      |
| #201  | 強さ以外                                                                                                                                                           | 未監査  | かたいやつ: 防御性能ベンチマークとChampion昇格Profileを定義する                                       |
| #202  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 番犬ヌーヌー: 特定定跡・局面領域へ特化するOpening Territory AIを設計する                                |
| #203  | 強さ以外                                                                                                                                                           | 未監査  | おばけ まる: 不完全な局所推論で指す intentionally weak Obake AI を設計・実装する                       |
| #204  | 強さ                                                                                                                                                             | 未監査  | 評価関数 + 学習型AI: Hybrid EvaluatorとAdaptive Search (time / con / inf) を実装する        |
| #206  | 強さ                                                                                                                                                             | 未監査  | 評価関数型AI: Handcrafted Evaluator + Confidence-aware Adaptive Search を設計・実装する     |
| #207  | 強さ以外                                                                                                                                                           | 未監査  | RandomAvoid: 悪手回避強度付きランダムAIを対戦データ生成エージェントとして設計・実装する                            |
| #213  | 基盤・ツール。使うAI/探索/計算資源を動的に切り替える。                                                                                                                                  | 未監査  | Meta-selector / Confidence Router / Compute Orchestratorを共通化する                 |
| #216  | 強さ＋別の目的                                                                                                                                                        | 未監査  | おばけ かどか: 不完全な盤面認識とKadoka Brainで「ここ」と指す超軽量AIを設計・実装する                            |
| #219  | 強さ。perfect-information側でAlphaZero系との差分。                                                                                                                        | 未監査  | Student of Games型: 完全情報・不完全情報を跨ぐ Guided Search + Self-play + Game Theory を実験する |
| #220  | 強さ＋別の目的                                                                                                                                                        | 未監査  | PSRO / Population exploitability型: AI Pool自体を学習アルゴリズムとして利用する                   |
| #221  | 強さ以外                                                                                                                                                           | 未監査  | MuZero / EfficientZero系: Learned World Model + Planning を実験する                  |
| #222  | 強さ                                                                                                                                                             | 未監査  | Sampled MuZero / Action Proposal: 巨大候補手空間を全列挙せず探索する                            |
| #223  | 強さ以外                                                                                                                                                           | 未監査  | Monte-Carlo Graph Search / Transposition共有型 Neural Searchを検証する                 |
| #224  | 基盤・ツール。「そのまま適用せず「belief-state search」という思想を抽出し、Mahjong Adapterへ落とす」とあり、探索手法の研究が主目的。                                                                            | 未監査  | ReBeL / Public Belief Search系: Mahjong向け不完全情報Search + Learningを研究する            |
| #225  | 強さ＋別の目的                                                                                                                                                        | 未監査  | DeepNash / Regularized Nash Dynamics型: 探索なしの非搾取的Policyを研究する                    |
| #226  | 強さ以外                                                                                                                                                           | 未監査  | DreamerV3型 World Model: Tetrisを起点に想像ロールアウト学習を実験する                              |
| #227  | 基盤・ツール。非incremental learnerをself-play/RLへ利用する。                                                                                                                 | 未監査  | LUGL型: LightGBM等の非incremental learnerをSelf-playへ組み込む実験                         |
| #228  | 強さ以外                                                                                                                                                           | 未監査  | Go-Explore / Archive-based Exploration思想を対局データ生成へ応用する                          |
| #229  | 強さ以外                                                                                                                                                           | 未監査  | CFR / CFR+ / Discounted CFRを不完全情報ゲーム用Strategy familyとして追加する                    |
| #230  | 強さ以外                                                                                                                                                           | 未監査  | Deep CFR / Neural Regret ApproximationをMahjong研究系へ追加する                         |
| #231  | 強さ＋別の目的                                                                                                                                                        | 未監査  | NFSP / Fictitious Self-Play系を混合戦略学習baselineとして追加する                             |
| #232  | 強さ                                                                                                                                                             | 未監査  | Gumbel AlphaZero / Gumbel MuZero: 少simulation Policy Improvementを実験する          |
| #233  | 強さ                                                                                                                                                             | 未監査  | Expert Iteration: Searchを教師、Fast Policyを生徒として循環学習する                            |
| #234  | 強さ                                                                                                                                                             | 未監査  | AlphaStar型 League Roles: Main / Main Exploiter / League ExploiterをAI Poolへ導入する |
| #235  | 強さ                                                                                                                                                             | 未監査  | Population Based Training: モデルだけでなく学習設定自体を進化させる                                |
| #236  | 強さ＋別の目的                                                                                                                                                        | 未監査  | Quality-Diversity / MAP-Elites型: 強さだけでなく戦略的多様性を保存する                            |
| #237  | 基盤・ツール。新しい学習則・探索則を提案する研究枠。                                                                                                                                     | 未監査  | AutoCFR / Algorithm Discovery: AIが新しい学習則・探索則を提案する研究枠を作る                        |
| #238  | 強さ                                                                                                                                                             | 未監査  | Joint Experience Best Response: League対局データを複数best-response学習へ再利用する            |
| #240  | 強さ＋別の目的                                                                                                                                                        | 未監査  | Rectified Nash Response / Open-ended Learningで戦略的ニッチを自動生成する                    |
| #241  | 強さ＋別の目的                                                                                                                                                        | 未監査  | Policy Distillation / Multi-teacher Consolidationをモデル軽量化と思想統合へ利用する             |
| #242  | 強さ                                                                                                                                                             | 未監査  | Learned Test-time Compute: 局面ごとに『考える量』自体を学習する                                  |
| #243  | 強さ＋別の目的                                                                                                                                                        | 未監査  | Opponent Modeling / Exploitability Router: 相手に応じて安全策と搾取策を切り替える                 |
| #244  | 強さ＋別の目的                                                                                                                                                        | 未監査  | NNUE / Incrementally Updatable Neural Evaluationを軽量評価familyとして研究する             |
| #245  | 基盤・ツール。move/action historyを系列として扱うモデルfamily。                                                                                                                   | 未監査  | Transformer / Game Sequence Model: 局面だけでなく対局履歴を直接学習する                          |
| #246  | 強さ＋別の目的                                                                                                                                                        | 未監査  | Decision Transformer / Return-conditioned PolicyをOffline Game Dataで実験する        |
| #247  | 基盤・ツール。軌跡生成そのものを探索する研究枠。                                                                                                                                       | 未監査  | Trajectory Transformer / Sequence Planning: 軌跡生成そのものを探索する研究枠                   |
| #248  | 強さ以外                                                                                                                                                           | 未監査  | Efficient Transformer / Linear Attentionを長履歴ゲーム向けに比較する                         |
| #249  | 強さ＋別の目的                                                                                                                                                        | 未監査  | Evolution Strategies / Genetic Optimizationを非微分可能なAI構成最適化へ使う                   |
| #250  | 強さ以外                                                                                                                                                           | 未監査  | Novelty Search: 勝率と独立に『新しい戦い方』を探索する                                            |
| #251  | 強さ＋別の目的                                                                                                                                                        | 未監査  | Model Soup / Weight Averaging: 複数checkpoint統合を安全に評価する                          |
| #252  | 強さ。根拠: 「学習中のcheckpoint振動を抑えるため、SWA/EMA/通常latest/bestを比較する」「league rating、old-generation regression、policy entropy、calibrationで比較」。                             | 未監査  | Stochastic Weight Averaging / EMAを長時間Self-play学習の安定化に比較する                      |
| #253  | 基盤・ツール。weight-spaceで統合できるか研究する。                                                                                                                                | 未監査  | Model Merging / Task ArithmeticをSpecialist統合の研究枠として検証する                        |
| #254  | 強さ。根拠: 「探索効率を直接改善する学習器を作る」「nodes/timeが減るか、同一timeではstrengthが上がるか」。                                                                                              | 未監査  | Learning to Search / Neural Move Ordering: 探索順序そのものを学習する                       |
| #255  | 強さ。根拠: 「LMR/extension等を固定heuristicだけでなく学習対象にする」「false pruneが致命的」。                                                                                              | 未監査  | Learned Search Extensions / Reductions: 深く読む枝と削る枝を学習する                         |
| #256  | 強さ。根拠: 「途中結果を常に返せるanytime構造を研究する」「Orchestratorはdeadline時点のbest-known moveを返す」。                                                                                 | 未監査  | Anytime Policy + Value: 計算時間に応じて段階的に強くなる単一AIを設計する                              |
| #257  | 強さ。根拠: 「複数の独立候補・評価trajectoryを生成し、一致度/分散をconfidenceとして利用する」「value/searchによる再評価を必須にする」。                                                                          | 未監査  | Self-Consistency / Multi-sample Deliberationを候補手生成へ応用する                        |
| #258  | 強さ。根拠: 「action headを直接共有するのではなく、抽象的なdecision conceptsを転移できるか研究する」「negative transferも正式に記録する」。                                                                  | 未監査  | Cross-game Representation Transfer: ゲーム固有Policyではなく抽象概念を転移する                   |
| #259  | 強さ＋別の目的。根拠: 「style/risk/tempo等の重みを変えて同じ表現から異なるPolicyを生成し」「AI Poolの低コスト多様化へ使う」。                                                                                 | 未監査  | Successor Features / Generalized Policy Improvementで再利用可能なValue分解を研究する         |
| #260  | 強さ＋別の目的。根拠: 「安定勝ち/高リスク逆転狙いを区別」「放銃/順位リスク」「risk preference」。                                                                                                     | 未監査  | Distributional Value / Return Distribution: 平均値ではなく結果分布を学習する                   |
| #261  | 強さ＋別の目的。根拠: 「softmax値をそのままconfidenceと呼ばず」「どの程度信用できるか」「abstention / ask-deeper-search」。                                                                         | 未監査  | Conformal / Calibrated Confidence: AIのconfidenceを実測誤差に結びつける                    |
| #262  | 強さ＋別の目的。根拠: 「異なるloss/data/opponent/styleを与えて相関誤差を減らす」「pairwise error correlationとunique-win contributionを測る」。                                                  | 未監査  | Diversity-Regularized Ensemble: Ensemble内の意図的な非同質化を学習する                        |
| #263  | 強さ＋別の目的。根拠: 「dataset mixを固定比率にせず」「一時的な弱点だけへ過適応しない」。                                                                                                            | 未監査  | Adaptive Dataset Curriculum: AIが次に学ぶデータ分布を選ぶ                                   |
| #264  | 強さ。根拠: 「同じ状態で選ばなかった候補をsearch/reanalysis/model ensembleで評価し、counterfactual training signalとして保存する」「観測・候補・推定値を分離」。                                               | 未監査  | Counterfactual Move Evaluation: 指さなかった候補手の価値も学習資産にする                           |
| #265  | 強さ以外。根拠: 「因果推論を「強さ保証」と誤認せず、モデル診断/データ生成技術として扱う。」「spurious feature検出」「explanation/debug」。                                                                        | 未監査  | Causal Feature Intervention: 評価特徴を操作してAI判断の因果性を検証する                            |
| #266  | 基盤・ツール。モデルfamilyを研究する。                                                                                                                                         | 未監査  | Graph Neural Network: 盤面・駒・関係性をGraphとして学習する                                    |
| #267  | 強さ。根拠: 「data augmentationだけでなくequivariant model/output mappingとして利用する」「sample efficiency、calibration、symmetry consistency error、strengthを測る」。                  | 未監査  | Symmetry / Equivariance: ゲーム対称性をモデルとデータ生成へ組み込む                                 |
| #268  | 基盤・ツール。外部Memoryから検索する。                                                                                                                                         | 未監査  | Retrieval-Augmented Game AI: 類似局面・過去探索を外部Memoryから検索する                          |
| #269  | 強さ。根拠: 「似た局面で過去の選択・結果・再評価を参照する」「未知相手や誤retrieval時にはmemory contributionを下げるconfidence gate」。                                                                     | 未監査  | Episodic Memory / Case-based Reasoning: 『前に似た失敗をした』を利用するAI                     |
| #270  | 強さ。根拠: 「catastrophic forgettingを起こさないためのcontinual learning family」「old-generation matchup、rare style、specialist benchmarkを継続測定」。                               | 未監査  | Continual Learning: 新世代学習で古い戦略を忘れない仕組みを比較する                                    |
| #271  | 強さ。根拠: 「以前できていたのに悪化したsampleをpriority replayへ戻す」「昔は正しかったが現在忘れた」。                                                                                                | 未監査  | Forgetting-aware Replay: 『忘れかけた局面』を自動的に再学習へ戻す                                  |
| #272  | 強さ。根拠: 「新opponent/style/rule variantへ少数episodeで適応する」「大量再学習なしで」。                                                                                                | 未監査  | Meta-learning / Fast Adaptation: 新しい相手・ルールvariantへ少数対局で適応する                    |
| #273  | 強さ＋別の目的。根拠: 「大量の完全別モデルを保存せず」「メモリ・速度・強さを比較する」。                                                                                                                  | 未監査  | Hypernetwork / Adapter生成: 局面・相手・スタイル条件から小型専門家を生成する                             |
| #274  | 基盤・ツール。階層型RLを研究する。                                                                                                                                             | 未監査  | Latent Plan / Option Learning: 1手ではなく中期的な方針を内部Actionとして学ぶ                      |
| #275  | 強さ＋別の目的。根拠: 「trajectory diversityを最大化するlatent skillを学び」「AI Poolの新しいspecialist候補を生成する」「データ多様性」。                                                                 | 未監査  | Unsupervised Skill Discovery: ラベルなしで異なる戦略スタイルを発見する                             |
| #276  | 強さ。根拠: 「representation pretraining」「Raw Model初期化に使える表現を得る」。                                                                                                    | 未監査  | Self-predictive Representation: 将来予測に必要な表現だけを自己教師ありで学ぶ                         |
| #277  | 強さ。根拠: 「sample efficiency、downstream policy/value strength」「scratch vs pretrained」。                                                                            | 未監査  | Masked Game Modeling: 棋譜・盤面・牌履歴の自己教師あり事前学習を行う                                  |
| #278  | 基盤・ツール。counterfactual baseline等を比較する。                                                                                                                          | 未監査  | Multi-agent Credit Assignment: Mahjongの多人数結果から局所判断を学習する                        |
| #279  | 基盤・ツール。学習時にのみ利用できるhidden state。                                                                                                                                | 未監査  | Privileged Teacher / Deployable Student: 学習時だけ完全情報を使う蒸留を研究する                   |
| #280  | 強さ。根拠: 「悪化理由をmaterial/tactical/risk/mobility/king safety/shape等のauxiliary lossへ分解する」「specialist学習」。                                                            | 未監査  | Regret / Mistake Decomposition: 『なぜ悪手だったか』を複数要因に分解して学ぶ                         |
| #281  | 基盤・ツール。根拠: 「自動ablation pipelineで効果を追跡する」「result registry」。                                                                                                     | 未監査  | Automated Ablation / Scientific AI Loop: AI自身が『何が効いたか』を継続実験する                  |
| #282  | 強さ＋別の目的。根拠: 「そのclusterだけを狙うspecialist/exploiterを生成する」「盲点発見能力が高ければAI Poolへ残す」。                                                                                  | 未監査  | Failure-driven AI Generation: 現行Bestの失敗局面から専用対抗AIを自動生成する                       |
| #283  | 基盤・ツール。根拠: 「machine-readableに定義する」「各ゲームAdapterがconcept estimator/label sourceの有無を宣言し」。                                                                         | 未監査  | Game Concept Ontology: 5ゲーム間で共有可能な抽象概念辞書を作る                                    |
| #284  | 強さ＋別の目的。根拠: 「候補間順位が不確かな箇所だけ追加search/model callsを投入する」「teacher target生成コストを削減する」。                                                                               | 未監査  | Uncertainty-aware Counterfactual Search: 反実仮想評価へ計算資源を集中する                      |
| #285  | 強さ。根拠: 「fixed-budgetで最終着手の誤選択率を下げられるか評価する」「探索優先度へ入れる」。                                                                                                         | 未監査  | Information Gain Search: 勝ち筋だけでなく『調べる価値』で探索枝を選ぶ                                |
| #286  | 強さ＋別の目的。根拠: 「相手の反応から情報を得られるaction」「勝率を犠牲にした過剰probeを防ぐbudget/risk constraint」。                                                                                  | 未監査  | Dual-control Opponent Probing: 強い手と情報収集手のトレードオフを研究する                           |
| #287  | 強さ。根拠: 「training league内では強いが未知strategyに崩れる問題」「held-out AI familiesを完全に学習から外し」。                                                                                | 未監査  | Robust MDP / Distribution Shift: 未知相手・未知データ分布に強いPolicyを研究する                    |
| #288  | 強さ。根拠: 「現行モデルのuncertainty・errorを最大化する局面generator」「hard datasetへ入れる」。                                                                                           | 未監査  | Adversarial Position Generation: 合法だが苦手な局面を自動生成する                              |
| #289  | 強さ以外。根拠: 「解釈結果を正しさと同一視せず」「診断に使う」。                                                                                                                              | 未監査  | Mechanistic Probing / Representation Diagnostics: モデル内部に何が表現されているか測る           |
| #290  | 基盤・ツール。異種AI合議でtargetを作る。                                                                                                                                       | 未監査  | Teacher Committee: 1人の強教師ではなく異種AI合議でtargetを作る                                  |
| #291  | 強さ＋別の目的。根拠: 「単一rating最大化ではなく」「strength / latency / memory / energy / calibration / diversity / robustness」。                                                    | 未監査  | Pareto AI Selection: 強さ・速度・多様性・安定性を多目的最適化する                                    |
| #292  | 強さ。根拠: 「move policyをChessへ移すのではなく、risk/optionality/forcingness等の共通concept headやrepresentation constraintだけを別ゲームへ蒸留する」。                                         | 未監査  | Cross-game Teacher Distillation: 別ゲーム教師から抽象headだけ蒸留する                          |
| #293  | 基盤・ツール。根拠: 「evidence graphを作る」「不採用手法も削除せず」「追跡」。                                                                                                                | 未監査  | Research Registry / Evidence Graph: AI思想・論文・実験・採否理由を追跡する                       |
| #297  | 基盤・ツール。根拠: 「共通イベントとして表現する」「共通イベント意味論」「v1イベント」「schema」。                                                                                                         | 未監査  | Collapse Event / Punishment Event 共通スキーマを定義する                                  |
| #298  | 強さ以外。根拠: 「相手が見逃した悪手が安全手として残る」「hidden false negative」「危険手教師」。危険手の検出精度が中心で、強さへの効果は本文に記載なし。                                                                       | 未監査  | Counterfactual Punishability を教師信号として導入する                                      |
| #299  | 強さ＋別の目的。根拠: 「「かたいやつ」の第一目的は負けないこと」「勝率向上のためにcatastrophic rateが悪化するCandidateは昇格不可」「安全に勝てるのに勝利を拒否する過剰防御」。                                                          | 未監査  | Over-Defense / Passivity Regression を検出する                                      |
| #300  | 強さ以外。根拠: 「「分からない = 安全」にはしない」「低信頼な安全判定をそのまま採用せず」。追加探索の budget は安全判定の補強として書かれており、強さへの効果は本文に記載なし。                                                                 | 未監査  | Uncertainty-aware Abstention / Escalation を設計する                                |
| #301  | 強さ。根拠: 「実戦的な強さを本気で追求する名前付き公式AI」「Kadokaでの実戦強度を最終目的」                                                                                                             | 未監査  | まだない世界: World Model + Planningを主軸に強さを追求するKadoka公式AI                            |
| #304  | 強さ                                                                                                                                                             | 未監査  | 砂漠のおてんば姫: Student of Games思想を主軸に強さを追求するKadoka公式AI                              |
| #305  | 強さ                                                                                                                                                             | 未監査  | 雪の村の死神ユキムラ: NNUE系高速評価 + 強化Alpha-Betaで強さを追求するKadoka公式AI                         |
| #307  | 強さ                                                                                                                                                             | 未監査  | トラップネズミ: Opponent Modeling + Safe Exploitationで実戦強度を追求するKadoka公式AI             |
| #308  | 強さ                                                                                                                                                             | 未監査  | 真昼のほうき星: Distributional Value + Risk-aware Decisionで最高クラスの実戦強度を目指すKadoka公式AI   |
| #309  | 強さ                                                                                                                                                             | 未監査  | 涙のハートゴーレム: CFR / Deep CFR + Counterfactual Learningで最高クラスを目指すKadoka公式AI        |
| #310  | 強さ＋別の目的                                                                                                                                                        | 未監査  | トレーニングセンターのライムちゃん: Failure-driven / Adversarial Learningで弱点を潰し続けるKadoka公式AI    |
| #312  | 強さ                                                                                                                                                             | 未監査  | エゴギターマシーン: Gumbel AlphaZero系の少量探索効率を極限まで高めるKadoka公式AI                          |
| #313  | 強さ                                                                                                                                                             | 未監査  | だから僕は将棋をやめた: Expert Iterationで探索と学習を反復強化するKadoka公式AI                           |
| #314  | 強さ                                                                                                                                                             | 未監査  | ピピ、ガガガ...ポカン: Retrieval-Augmented / Episodic Memoryで経験を検索・再利用するKadoka公式AI      |
| #315  | 強さ                                                                                                                                                             | 未監査  | ヒトモドキ: Transformer / Game Sequence Modelで対局履歴を理解するKadoka公式AI                   |
| #316  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 神意ゼミの劣等生 ユナ: Privileged Teacher → Deployable Studentで特権知識を実戦AIへ圧縮するKadoka公式AI  |
| #318  | 強さ以外。学習するのは強さではなく正しさである。                                                                                                                                       | 未監査  | タダシサノウタ: 合法/違法フィードバックだけから将棋ルールを重みに獲得する公式AI                                     |
| #319  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 不気味な種: 評価関数そのものを自己合成・進化させて勝ちに行くSymbolic Evaluation公式AI                         |
| #320  | 強さ＋別の目的                                                                                                                                                        | 未監査  | Doorsへようこそ: 手作り評価を極力排し巨大Neural Networkの算術だけで勝ちに行く公式AI                          |
| #322  | 強さ＋別の目的                                                                                                                                                        | 未監査  | あなたはhejkrfikfですか？: 合法手を順番にYes/No判定して最初に受理した手を指すSequential Accept/Reject公式AI    |
| #324  | 強さ＋別の目的                                                                                                                                                        | 未監査  | アリの巣: 物理エンジン上の進化するアリ集団で合法手の餌を選ぶSwarm公式AI                                       |
| #325  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 酒酔いアメーバ: 自軍の駒数を増殖させることを重視するMaterial-Count公式AI                                  |
| #326  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 迷宮の入口: 負けない範囲で局面複雑性と相手探索負荷を最大化する公式AI                                           |
| #327  | 強さ＋別の目的。本文に「maximize game win probability while minimizing unnecessary self compute」とあり勝率が目的ですが、「同じ勝率なら、より少ない自己計算で達成した個体を高く評価できる」とあり、自己計算量の削減が別の目的として明記されています。 | 未監査  | 新幹線トビウオ: 自分の将来探索を単純化し持ち時間を温存するSelf-Simplification公式AI                          |
| #328  | 基盤・ツール。本文に「独立した研究familyとして設計する」「同一Rule Discovery frameworkをGame Adapter越しに評価」とあり、複数の AI                                                                        | 未監査  | Game Discovery AI群: ルールを自力発見しながら同時に強くなるCross-Game研究基盤                          |
| #330  | 強さ＋別の目的。本文に「愉快なヒーローはRule Discoveryを勝つための手段として使う」とあり、勝ちが目的です。一方、「明示的なRule Beliefを構築」することが別の目的として明記されています。                                                       | 未監査  | 愉快なヒーロー: 明示Rule Beliefを構築しながら未知ゲームで強くなる公式AI                                    |
| #331  | 強さ＋別の目的。本文に「そのまま強くなる公式AI」とあり強さが目的ですが、「ルールを人間可読な形へ明示的に整理することへ拘らず」とあり、明示的なルールを持たない経験型の学習                                                                         | 未監査  | 危ない筋肉: 潜在World Modelでルールを身体的に覚えながら未知ゲームで強くなる公式AI                               |
| #332  | 強さ＋別の目的。本文に「最終rewardはgame strength」「本命は、説明を中間インターフェースにすることで探索・反証・自己修正を分業し、単一モデルが見逃す悪手を減らすこと」とあり、強さが最終目的ですが、説明を中間インターフェースとする設計                                  | 未監査  | Worker–Explainer–Critic: 着手の理由を敵対的に立証・反証する3層ゲームAI                              |
| #333  | 強さ＋別の目的。本文に「最終的な棋力と悪手耐性を高める」とあり強さが目的ですが、「説明可能性は副次的成果」とあり、着手を反対尋問で検証する仕組み                                                                                       | 未監査  | 司法裁判所: Worker・Explainer・Criticの敵対的3層審理で着手を検証する公式AI                             |
| #335  | 強さ以外。本文の中心研究問いは「どのような探索多様性・頑健性・学習データが生まれるか」を明らかにすることで、勝率最大化は目的として書かれていません。                                                                                     | 未監査  | 探索者: 思考・探索・行動のすべてを技能判定するTRPG型公式AI                                              |
| #337  | 強さ＋別の目的。本文に「勝てる範囲で可能な限りかまいたちへ寄せる」「戦法への忠誠心が勝利より上になることが最大の失敗」とあり、勝利が優先される一方、戦法の領域                                                                                | 未監査  | たつまき: かまいたち戦法領域を極端に専門化する定石特化公式AI                                               |
| #338  | 強さ＋別の目的。本文に「地下鉄化成功率ではなく、地下鉄を使った最終的な勝率を最適化する。」「戦法への忠誠より勝利を優先」とあり強さが目的ですが、「飛車の長距離再配置という戦略構造」を専門化する別の目的も明記されています。                                                 | 未監査  | 地下鉄言霊線: 地下鉄飛車の路線・転線・攻撃出口を極端に専門化する公式AI                                          |
| #339  | 強さ＋別の目的。本文に「限られた金銀という炭素を、いつ・どこまで結晶化して守備へ固定すれば最終勝率が最大になるか」とあり勝率が目的ですが、守備資源配分という別の評価軸を明示的に学習する点が特徴です。                                                            | 未監査  | 炭素呼吸: ダイヤモンド美濃の結晶構造・守備資源配分を極端に専門化する公式AI                                        |
| #340  | 強さ＋別の目的。本文に「玉を箱へ入れることで得られる局所安全性と、逃走自由度・攻撃資源・手数を失う代償を同時に最適化する」とあり、勝ちに必要な安全性と、箱入り娘という形の専門性                                                                       | 未監査  | 隣の席の秋沢愛菜: 箱入り娘の閉鎖安全圏・逃走自由度を極端に専門化する公式AI                                        |
| #341  | 強さ。本文に「その戦型へ入った時には汎用AIより明確に高い棋力を出すことを要求する」「SpecialistStrength(opening_territory) > GeneralEngineStrength(opening_territory)」とあり、目的は戦型内の強さです。                   | 未監査  | 夕焼けガニ: カニカニ銀を局所最強まで研究し尽くす定石特化公式AI                                              |
| #342  | 強さ＋別の目的。本文に「max WinRate」とある一方、「strategy_identity = 間宮久夢流 / 入玉志向」という制約が明記され、戦法の同一性を保つことが目的に含まれます。                                                               | 未監査  | フンコロガシ: 間宮久夢流を現代AIで極限研究する入玉特化Oddball公式AI                                       |
| #343  | 強さ＋別の目的。本文に「勝利を第一目的として維持したまま」とあり強さが前提ですが、「勝利までの残り距離そのものを縮める」速度の最適化が別の目的として明記されています。                                                                            | 未監査  | 特急レモン号: 勝率を守りながら勝利までの時間を最短化する速度最適化公式AI                                         |
| #344  | 強さ＋別の目的。本文に「勝利を第一目的として維持したまま」とあり強さが前提ですが、「相手の定石・専門territory・事前計算・得意局面から時間をかけて離脱する」ことが別の目的として明記されています。                                                          | 未監査  | ゆっくりこっくりカタツムリ: 勝率を守りながら長期戦で相手の得意領域を抜ける公式AI                                     |
| #345  | 強さ＋別の目的。経験勝率が最も高い手を機械的に選ぶ。                                                                                                                                     | 未監査  | リーグデータベースゴー: 全リーグ棋譜を集合記憶として直接参照する公式AI                                          |
| #346  | 強さ以外。リーグ全体の平均の手を打つ。                                                                                                                                            | 未監査  | リーグデータベースインデックス: 全リーグ棋譜から平均的な手を指す集合平均公式AI                                      |
| #347  | 強さ＋別の目的。本文に「maximize WinRate」の制約として「strategy_identity = 稲庭戦法」が明記され、戦法の同一性                                                                                      | 未監査  | 今年は不作だなあ: 稲庭戦法を現代AIで本気で再研究するOddball公式AI                                        |
| #348  | 強さ＋別の目的。本文に「maximize WinRate」とある一方、「subject to: strategy_identity = 鬼殺しFamily」と戦法の同一性を制約として明記しています。                                                            | 未監査  | ハイパーアルコール: 鬼殺しを対策済み現代AI相手に極限修復するOddball公式AI                                    |
| #349  | 強さ。本文に「局所最強まで研究する」「同compute / 同time-control / 同base model条件で、角換わり腰掛け銀territoryから開始した対局では強力な汎用AIを明確に上回る」とあり、目的は戦型内の強さです。                                        | 未監査  | 空中庭園ロールランド: 角換わり腰掛け銀を局所最強まで研究する正統派公式AI                                         |
| #350  | 強さ＋別の目的。本文に「通常の公式AIと同じく勝利を第一目的として学習・探索し」とあり強さが第一ですが、「珍しい手を積極的に選ぶ」ことが別の目的として明記されています。                                                                           | 未監査  | 最後の生娘: 滅多に指されない手から未踏のゲーム木を開拓する希少手志向公式AI                                        |
| #351  | 強さ以外。リーグで一番指されていない方へ行く。                                                                                                                                        | 未監査  | リーグデータベースマイナー: リーグ最少頻度の合法手を掘り続けるCoverage探索公式AI                                 |
| #352  | 強さ以外。本文に「Rating最大化ではなく、Dataset / Exploration Valueも正式評価する。」とあり、目的は探索分布・棋譜多様性・rare-state coverage の生成です。「Strength × Diversity評価基盤」は共通の評価基盤として含まれます。             | 未監査  | Random Family: 乱数を入れる場所を分離した探索AI群とStrength × Diversity評価基盤                     |
| #353  | 強さ＋別の目的。計算量を抑えながらランダム探索より大幅に強く、通常探索より多様なAI。                                                                                                                    | 未監査  | 猫の手: ランダムに拾った少数候補の中だけ本気で最善手を選ぶ公式AI                                             |
| #354  | 強さ以外。目的は最善手を指すことではなく、中央帯の判定。                                                                                                                                   | 未監査  | Median-Band Random AI: 強い探索器で評価中央値付近の5手を抽出しランダム着手する公式AI                        |
| #356  | 強さ＋別の目的。先手は「普通に強いAIとして勝ちに行く」とあり強さが目的ですが、後手は「千日手による引き分けを主目的」とあり、強さ以外の目的も明記されています。                                                                               | 未監査  | 一揆千日: 先手は正統派で勝ち、後手は千日手を徹底追求する先後非対称公式AI                                         |
| #357  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 鳴: 駒の成り・敵陣侵入・成駒連鎖を重視するPromotion特化公式AI                                          |
| #358  | 強さ以外                                                                                                                                                           | 監査済み | ノットマイナス: ランダム順に探索し最初の評価値0以上の手を即採用する公式AI                                        |
| #359  | 強さ以外                                                                                                                                                           | 監査済み | ダイナミックマシン: 着手前後の盤面状態変化量を最大化する公式AI                                              |
| #360  | 強さ以外                                                                                                                                                           | 未監査  | スタティックマシン: 着手前後の盤面状態変化量を最小化する公式AI                                              |
| #361  | 強さ以外                                                                                                                                                           | 未監査  | Shougi man Lv1〜Lv4: 棋力帯別の人間棋譜だけから「人間が打ちやすい手」を学ぶHuman Policy AI                 |
| #362  | 強さ以外                                                                                                                                                           | 未監査  | 音楽AI: 棋譜を音楽へ変換し「良い曲になる手」を選ぶ公式AI                                                |
| #369  | 強さ以外                                                                                                                                                           | 未監査  | シーソー: 盤面の左右対称性を追求し崩れた均衡を修復する公式AI                                               |
| #370  | 強さ以外                                                                                                                                                           | 未監査  | Gaka: 将棋盤をキャンバスとして「良い絵」になる盤面を描く公式AI                                            |
| #371  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 未来人: 遠い未来で回収される「伏線手」を評価する長期Delayed-Credit公式AI                                  |
| #372  | 強さ以外                                                                                                                                                           | 未監査  | 流砂の番人: 「試合の流れ」を信じてオカルト打ちするHistory/Momentum公式AI                                 |
| #374  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 若者よ、前だけ向いて歩け: 未来の最大後悔を最小化するMinimax Regret公式AI                                  |
| #375  | 強さ以外                                                                                                                                                           | 未監査  | 諸葛亮二世: 一度立てた作戦を継続し計画変更にコストを課す一貫性公式AI                                           |
| #376  | 強さ以外                                                                                                                                                           | 未監査  | 逃げるは恥だが役に立つ: 相手の最も怖い反撃を過大評価して逃げる「臆病者」公式AI                                      |
| #377  | 強さ                                                                                                                                                             | 未監査  | 大工の血税: 障害物と工事費を見ながらダイクストラ法で相手玉への攻撃路を建設する公式AI                                   |
| #379  | 強さ                                                                                                                                                             | 未監査  | かたいやつ: 「負けない > 勝つ > 相手に判断を要求する」辞書順目的関数を実装する                                    |
| #380  | 強さ                                                                                                                                                             | 未監査  | かたいやつ: 相手のミス検出と Safe Conversion モードを設計する                                       |
| #387  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 運命の案内人: 相手の望ましい未来の前提条件を逆算し因果鎖を破壊する公式AI                                         |
| #388  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 十字架のロザリオ: 事故後の復旧可能性を「保険」として評価する公式AI                                            |
| #389  | 強さ＋別の目的                                                                                                                                                        | 未監査  | エッグラ銀行: 現在の損失を「借金」として発行し将来の返済計画で採算を取る公式AI                                      |
| #390  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 震度レーダー: 仮想摂動で盤面の断層・脆弱点・連鎖崩壊を探す地質調査AI                                           |
| #391  | 強さ以外                                                                                                                                                           | 未監査  | 命絆: 小さな方策生物が繁殖・淘汰・突然変異・共生する生態系AI                                               |
| #392  | 強さ以外                                                                                                                                                           | 未監査  | あの日見た灯火はもうここにはない: 情報を意図的に忘却して判断の頑健性と依存性を測る公式AI                                 |
| #393  | 強さ＋別の目的                                                                                                                                                        | 未監査  | Who is your father？: 純粋な遺伝的アルゴリズムだけで世代交代しChampionを作る公式AI                       |
| #394  | 強さ＋別の目的                                                                                                                                                        | 未監査  | ボウケンシャA: HP / MP / Skillで持ち時間を資源管理する公式AI                                       |
| #395  | 強さ以外                                                                                                                                                           | 未監査  | メタルスライムのロム: 逃げて守り、殴り合いそのものを避けるDisengagement AI                                 |
| #397  | 強さ                                                                                                                                                             | 未監査  | 泉のクリスタルスライム: ResNet系Policy/Valueモデルを全力で強くする公式AI                                |
| #398  | 強さ                                                                                                                                                             | 未監査  | ウィードスライム: ConvNeXt系modern ConvNetを全力で強くする公式AI                                  |
| #399  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 山の上のプロペラスライム: EfficientNet系MBConvを将棋盤向けに最適化する高効率強豪AI                           |
| #400  | 強さ＋別の目的                                                                                                                                                        | 未監査  | リリカルスライム: MobileNetの超軽量推論を大量探索へ変換するSearch-First公式AI                            |
| #401  | 強さ＋別の目的                                                                                                                                                        | 未監査  | おばけのゆゆる君: GhostNetの冗長feature生成を活かす超軽量Policy/Value公式AI                          |
| #402  | 強さ                                                                                                                                                             | 未監査  | 魔女ヒヒル: CNNの局所表現と81升Global Attentionを融合する強豪Hybrid AI                            |
| #403  | 強さ                                                                                                                                                             | 未監査  | 熊のリン: 利き・守り・長距離線を明示的graphとして学ぶ純GNN公式AI                                         |
| #404  | 強さ                                                                                                                                                             | 未監査  | 案山子のユキナ: CNNの盤面形状とGNNの関係表現を融合する強豪Hybrid AI                                     |
| #405  | 強さ以外                                                                                                                                                           | 未監査  | ブザービーター: 勝敗とは独立に「ゲームを終わらせること」を評価するTermination AI                               |
| #406  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 図書委員のリンネ: 探索知識を大量生成・収蔵・再利用し評価関数まで育てるPersistent Library AI                      |
| #410  | 強さ以外                                                                                                                                                           | 未監査  | 私だけの王子様: 王手をかけられる未来そのものを全力で避けるCheck-Avoidance公式AI                              |
| #412  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 将棋打ちのJS: JavaScriptだけでブラウザ上を走る超軽量評価関数公式AI                                      |
| #414  | 強さ                                                                                                                                                             | 未監査  | ちょっといい頭脳: 現在局面だけを異常に深く考えるPresent-Only Static Reasoner公式AI                      |
| #415  | 強さ以外                                                                                                                                                           | 未監査  | トレンド-マシン: 対戦相手が同一局面で最後に指した手を記憶・模倣するPersistent Recency AI                       |
| #416  | 強さ                                                                                                                                                             | 未監査  | 地底探索機: Rust高速幅優先探索・Hash再利用・Persistent Search Cacheで時間予算を掘り尽くす公式AI              |
| #418  | 強さ＋別の目的                                                                                                                                                        | 未監査  | どこか物憂げな少女: 戦略仮説を立て自ら反証し続けるHypothesis–Falsification公式AI                         |
| #419  | 強さ＋別の目的                                                                                                                                                        | 未監査  | 松本陽菜生徒会長: 強い評価関数へ異議申立てし再評価で結論を覆すAdversarial Re-evaluation公式AI                  |

## #500 データ生成参加者

| 参加者                 | 状態   |
| ------------------- | ---- |
| `dg_material_r0`    | 監査済み |
| `dg_material_r1`    | 監査済み |
| `dg_material_r2`    | 監査済み |
| `dg_material_r3`    | 監査済み |
| `dg_king_safety_r0` | 監査済み |
| `dg_king_safety_r1` | 監査済み |
| `dg_king_safety_r2` | 監査済み |
| `dg_king_safety_r3` | 監査済み |
| `dg_mobility_r0`    | 監査済み |
| `dg_mobility_r1`    | 監査済み |
| `dg_mobility_r2`    | 監査済み |
| `dg_mobility_r3`    | 監査済み |
| `dg_control_r0`     | 監査済み |
| `dg_control_r1`     | 監査済み |
| `dg_control_r2`     | 監査済み |
| `dg_control_r3`     | 監査済み |
| `dg_tactical_r0`    | 監査済み |
| `dg_tactical_r1`    | 監査済み |
| `dg_tactical_r2`    | 監査済み |
| `dg_tactical_r3`    | 監査済み |
| `dg_balanced_r0`    | 監査済み |
| `dg_balanced_r1`    | 監査済み |
| `dg_balanced_r2`    | 監査済み |
| `dg_balanced_r3`    | 監査済み |
| `dg_attack_r0`      | 監査済み |
| `dg_attack_r1`      | 監査済み |
| `dg_attack_r2`      | 監査済み |
| `dg_attack_r3`      | 監査済み |
| `dg_defense_r0`     | 監査済み |
| `dg_defense_r1`     | 監査済み |
| `dg_defense_r2`     | 監査済み |
| `dg_defense_r3`     | 監査済み |
| `dg_promotion_r0`   | 監査済み |
| `dg_promotion_r1`   | 監査済み |
| `dg_promotion_r2`   | 監査済み |
| `dg_promotion_r3`   | 監査済み |
| `dg_development_r0` | 監査済み |
| `dg_development_r1` | 監査済み |
| `dg_development_r2` | 監査済み |
| `dg_development_r3` | 監査済み |
| `dg_drop_r0`        | 監査済み |
| `dg_drop_r1`        | 監査済み |
| `dg_drop_r2`        | 監査済み |
| `dg_drop_r3`        | 監査済み |
| `dg_endgame_r0`     | 監査済み |
| `dg_endgame_r1`     | 監査済み |
| `dg_endgame_r2`     | 監査済み |
| `dg_endgame_r3`     | 監査済み |
| `dg_opening_mix`    | 監査済み |
| `dg_opening_break`  | 監査済み |
| `dg_sacrifice`      | 監査済み |
| `dg_counterattack`  | 監査済み |
| `dg_exchange`       | 監査済み |
| `dg_contact_avoid`  | 監査済み |
| `dg_comeback`       | 監査済み |
| `dg_conversion`     | 監査済み |
| `dg_rare_move`      | 監査済み |
| `dg_disagreement`   | 監査済み |
| `dg_frontier`       | 監査済み |
| `dg_weight_mix`     | 監査済み |
