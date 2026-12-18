# 手法単体AI（Tomiya pure）の構築キュー

- 状態: 現行
- 最終確認日: 2026-12-18

## 要約

名前なしで、1つの手法だけを単独のAIとして作る Issue を一覧にします。対象は 86 件です。名前は「Tomiya pure \<手法名> AI」とします。名前付きAI（公式AI）の構成 Issue、基盤、ツール、文書は対象外です。判断保留の 8 件は、主担当が決めるまで作りません。

この一覧の各 AI は、[AI構築キュー](AI_BUILD_QUEUE.md) の規則に従って作ります。設計書にある項目を、コストを理由に省きません。

## 対象（A: 手法単体AI）

| Issue                                                             | 名前（提案）                                                           | 備考         |
| ----------------------------------------------------------------- | ---------------------------------------------------------------- | ---------- |
| [#219](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/219) | Tomiya pure Student of Games AI                                  | 手法単体を単独AI化 |
| [#220](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/220) | Tomiya pure PSRO AI                                              | 手法単体を単独AI化 |
| [#221](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/221) | Tomiya pure MuZero / EfficientZero AI                            | 手法単体を単独AI化 |
| [#222](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/222) | Tomiya pure Sampled MuZero AI                                    | 手法単体を単独AI化 |
| [#223](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/223) | Tomiya pure Monte-Carlo Graph Search AI                          | 手法単体を単独AI化 |
| [#224](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/224) | Tomiya pure ReBeL / Public Belief Search AI                      | 手法単体を単独AI化 |
| [#225](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/225) | Tomiya pure DeepNash / Regularized Nash Dynamics AI              | 手法単体を単独AI化 |
| [#226](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/226) | Tomiya pure DreamerV3 AI                                         | 手法単体を単独AI化 |
| [#227](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/227) | Tomiya pure LUGL AI                                              | 手法単体を単独AI化 |
| [#228](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/228) | Tomiya pure Go-Explore AI                                        | 手法単体を単独AI化 |
| [#229](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/229) | Tomiya pure CFR / CFR+ / Discounted CFR AI                       | 手法単体を単独AI化 |
| [#230](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/230) | Tomiya pure Deep CFR AI                                          | 手法単体を単独AI化 |
| [#231](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/231) | Tomiya pure NFSP / Fictitious Self-Play AI                       | 手法単体を単独AI化 |
| [#232](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/232) | Tomiya pure Gumbel AlphaZero / Gumbel MuZero AI                  | 手法単体を単独AI化 |
| [#233](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/233) | Tomiya pure Expert Iteration AI                                  | 手法単体を単独AI化 |
| [#234](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/234) | Tomiya pure AlphaStar League Roles AI                            | 手法単体を単独AI化 |
| [#235](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/235) | Tomiya pure Population Based Training AI                         | 手法単体を単独AI化 |
| [#236](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/236) | Tomiya pure Quality-Diversity / MAP-Elites AI                    | 手法単体を単独AI化 |
| [#237](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/237) | Tomiya pure AutoCFR AI                                           | 手法単体を単独AI化 |
| [#238](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/238) | Tomiya pure Joint Experience Best Response AI                    | 手法単体を単独AI化 |
| [#240](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/240) | Tomiya pure Rectified Nash Response AI                           | 手法単体を単独AI化 |
| [#241](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/241) | Tomiya pure Policy Distillation / Multi-teacher Consolidation AI | 手法単体を単独AI化 |
| [#242](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/242) | Tomiya pure Learned Test-time Compute AI                         | 手法単体を単独AI化 |
| [#243](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/243) | Tomiya pure Opponent Modeling / Exploitability Router AI         | 手法単体を単独AI化 |
| [#244](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/244) | Tomiya pure NNUE AI                                              | 手法単体を単独AI化 |
| [#245](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/245) | Tomiya pure Transformer / Game Sequence Model AI                 | 手法単体を単独AI化 |
| [#246](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/246) | Tomiya pure Decision Transformer AI                              | 手法単体を単独AI化 |
| [#247](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/247) | Tomiya pure Trajectory Transformer AI                            | 手法単体を単独AI化 |
| [#248](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/248) | Tomiya pure Efficient Transformer / Linear Attention AI          | 手法単体を単独AI化 |
| [#249](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/249) | Tomiya pure Evolution Strategies / Genetic Optimization AI       | 手法単体を単独AI化 |
| [#250](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/250) | Tomiya pure Novelty Search AI                                    | 手法単体を単独AI化 |
| [#251](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/251) | Tomiya pure Model Soup AI                                        | 手法単体を単独AI化 |
| [#252](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/252) | Tomiya pure SWA / EMA AI                                         | 手法単体を単独AI化 |
| [#253](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/253) | Tomiya pure Model Merging / Task Arithmetic AI                   | 手法単体を単独AI化 |
| [#254](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/254) | Tomiya pure Neural Move Ordering AI                              | 手法単体を単独AI化 |
| [#255](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/255) | Tomiya pure Learned Search Extensions / Reductions AI            | 手法単体を単独AI化 |
| [#256](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/256) | Tomiya pure Anytime Policy + Value AI                            | 手法単体を単独AI化 |
| [#257](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/257) | Tomiya pure Self-Consistency / Multi-sample Deliberation AI      | 手法単体を単独AI化 |
| [#258](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/258) | Tomiya pure Cross-game Representation Transfer AI                | 手法単体を単独AI化 |
| [#259](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/259) | Tomiya pure Successor Features / GPI AI                          | 手法単体を単独AI化 |
| [#260](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/260) | Tomiya pure Distributional Value AI                              | 手法単体を単独AI化 |
| [#261](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/261) | Tomiya pure Conformal / Calibrated Confidence AI                 | 手法単体を単独AI化 |
| [#262](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/262) | Tomiya pure Diversity-Regularized Ensemble AI                    | 手法単体を単独AI化 |
| [#263](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/263) | Tomiya pure Adaptive Dataset Curriculum AI                       | 手法単体を単独AI化 |
| [#264](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/264) | Tomiya pure Counterfactual Move Evaluation AI                    | 手法単体を単独AI化 |
| [#266](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/266) | Tomiya pure Graph Neural Network AI                              | 手法単体を単独AI化 |
| [#267](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/267) | Tomiya pure Symmetry / Equivariance AI                           | 手法単体を単独AI化 |
| [#268](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/268) | Tomiya pure Retrieval-Augmented AI                               | 手法単体を単独AI化 |
| [#269](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/269) | Tomiya pure Episodic Memory / Case-based Reasoning AI            | 手法単体を単独AI化 |
| [#270](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/270) | Tomiya pure Continual Learning AI                                | 手法単体を単独AI化 |
| [#271](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/271) | Tomiya pure Forgetting-aware Replay AI                           | 手法単体を単独AI化 |
| [#272](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/272) | Tomiya pure Meta-learning / Fast Adaptation AI                   | 手法単体を単独AI化 |
| [#273](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/273) | Tomiya pure Hypernetwork / Adapter Generation AI                 | 手法単体を単独AI化 |
| [#274](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/274) | Tomiya pure Latent Plan / Option Learning AI                     | 手法単体を単独AI化 |
| [#275](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/275) | Tomiya pure Unsupervised Skill Discovery AI                      | 手法単体を単独AI化 |
| [#276](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/276) | Tomiya pure Self-predictive Representation AI                    | 手法単体を単独AI化 |
| [#277](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/277) | Tomiya pure Masked Game Modeling AI                              | 手法単体を単独AI化 |
| [#278](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/278) | Tomiya pure Multi-agent Credit Assignment AI                     | 手法単体を単独AI化 |
| [#279](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/279) | Tomiya pure Privileged Teacher / Deployable Student AI           | 手法単体を単独AI化 |
| [#280](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/280) | Tomiya pure Regret Decomposition AI                              | 手法単体を単独AI化 |
| [#281](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/281) | Tomiya pure Automated Ablation Loop AI                           | 手法単体を単独AI化 |
| [#282](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/282) | Tomiya pure Failure-driven AI Generation AI                      | 手法単体を単独AI化 |
| [#284](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/284) | Tomiya pure Uncertainty-aware Counterfactual Search AI           | 手法単体を単独AI化 |
| [#285](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/285) | Tomiya pure Information Gain Search AI                           | 手法単体を単独AI化 |
| [#286](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/286) | Tomiya pure Dual-control Opponent Probing AI                     | 手法単体を単独AI化 |
| [#287](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/287) | Tomiya pure Robust MDP AI                                        | 手法単体を単独AI化 |
| [#288](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/288) | Tomiya pure Adversarial Position Generation AI                   | 手法単体を単独AI化 |
| [#290](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/290) | Tomiya pure Teacher Committee AI                                 | 手法単体を単独AI化 |
| [#292](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/292) | Tomiya pure Cross-game Teacher Distillation AI                   | 手法単体を単独AI化 |
| [#332](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/332) | Tomiya pure Worker-Explainer-Critic AI                           | 手法単体を単独AI化 |
| [#474](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/474) | Tomiya pure Beam Search AI                                       | 手法単体を単独AI化 |
| [#475](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/475) | Tomiya pure Flat Monte Carlo AI                                  | 手法単体を単独AI化 |
| [#476](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/476) | Tomiya pure Decision Tree AI                                     | 手法単体を単独AI化 |
| [#477](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/477) | Tomiya pure Random Forest AI                                     | 手法単体を単独AI化 |
| [#478](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/478) | Tomiya pure Gradient Boosting AI                                 | 手法単体を単独AI化 |
| [#479](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/479) | Tomiya pure SVM AI                                               | 手法単体を単独AI化 |
| [#480](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/480) | Tomiya pure k-Nearest Neighbors AI                               | 手法単体を単独AI化 |
| [#481](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/481) | Tomiya pure Naive Bayes AI                                       | 手法単体を単独AI化 |
| [#482](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/482) | Tomiya pure Best-First Search AI                                 | 手法単体を単独AI化 |
| [#483](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/483) | Tomiya pure SSS\* AI                                             | 手法単体を単独AI化 |
| [#484](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/484) | Tomiya pure Simulated Annealing AI                               | 手法単体を単独AI化 |
| [#485](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/485) | Tomiya pure Tabu Search AI                                       | 手法単体を単独AI化 |
| [#486](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/486) | Tomiya pure CMA-ES AI                                            | 手法単体を単独AI化 |
| [#487](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/487) | Tomiya pure Cross-Entropy Method AI                              | 手法単体を単独AI化 |
| [#488](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/488) | Tomiya pure Thompson Sampling AI                                 | 手法単体を単独AI化 |
| [#489](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/489) | Tomiya pure EXP3 AI                                              | 手法単体を単独AI化 |

## 判断保留（D: 作らない・主担当が決める）

| Issue                                                             | 内容   | 保留の理由                                               |
| ----------------------------------------------------------------- | ---- | --------------------------------------------------- |
| [#204](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/204) | 判断保留 | Hybrid Evaluator+Adaptive Searchの複合。名前なしAIか手法単体か不明  |
| [#206](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/206) | 判断保留 | Handcrafted Evaluator+Confidence-aware Searchの複合。同上 |
| [#207](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/207) | 判断保留 | RandomAvoid。データ生成用エージェントで名前付き相当か不明                  |
| [#239](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/239) | 判断保留 | Nash Averaging。評価指標でAI手法ではない可能性                     |
| [#265](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/265) | 判断保留 | 因果介入による検証。AI本体か診断ツールか不明                             |
| [#283](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/283) | 判断保留 | 概念辞書。データ基盤かAIか不明                                    |
| [#289](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/289) | 判断保留 | 診断ツールだがモデル解析手法。C寄り                                  |
| [#291](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/291) | 判断保留 | 多目的選択手法。Pool運用機能かAIか不明                              |

## 重複候補

同じ系統の手法は、統合するかどうかを主担当が決めるまで別々に扱います。統合の候補は次のとおりです。

- Model Soup / Model Merging / SWA・EMA
- Retrieval-Augmented / Episodic Memory・Case-based
- MuZero・EfficientZero / Sampled MuZero / Gumbel MuZero
- Transformer / Decision Transformer / Trajectory Transformer / Efficient Transformer
- Expert Iteration / Policy Distillation
- Privileged Teacher / Cross-game Teacher Distillation / Teacher Committee
- Quality-Diversity / Novelty Search
- PSRO / Rectified Nash Response / League Roles / JEBR
- CFR / Deep CFR / AutoCFR

## 関連

- [AI構築キュー（名前付きAI）](AI_BUILD_QUEUE.md)
- [手法の Issue 一覧（カタログ）](../ai_catalog/OPERATION.md)
