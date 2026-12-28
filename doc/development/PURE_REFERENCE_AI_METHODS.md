# 名前なし手法単体AIの個別設計（#493 の候補）

- 目的: 個別Issueを持たない名前なしAI 42体を、1体ずつ実装に着手できる形で定めます。
- 状態: 現行（設計のみ。実装と対局は未実施）
- 最終確認日: 2026-12-28

## 要約

[#493](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/493) の初期方針を、[#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473) が求める項目（目的、入力、着手、学習、合法性、予算、比較対象、評価、Registry ID、完了条件）に展開した文書です。候補の数と除外理由は [名前なしAIの対応台帳](PURE_REFERENCE_AI_COVERAGE.md) にあります。#474〜#489 の16体は [別の文書](PURE_REFERENCE_AI_DESIGN.md) にあります。

## 全個体の共通契約

- 種別: すべて独立した対局個体です。Registry ID は見出しの識別子です。
- 入力: 局面、対局履歴、思考予算（時間・node数）、seed、固定したモデルの版。
- 出力: 合法手、評価値、消費量、停止理由、trace。
- 合法性: 合法手の生成と終局・千日手・連続王手の判定は共通Core（#217）に任せます。独自に生成しません。
- 予算: 開始時に合法な退避手を確保し、期限と中止を各展開・推論の前後で確認します。
- 評価関数: 「pure_evaluation の評価」と書いた個体は、同じ版の重みを使います。
- 学習: 対局単位で train と heldout を分けます。対局中のcheckpointは固定します。
- 評価: 各項の比較対象と、同じ予算の先後ペアで対局します。勝率、悪手率、p95着手時間、メモリと、各項の固有指標を記録します。
- 完了条件: 合法性違反ゼロ、固定seedの再現、各項の試験、Registry登録、リーグ対局のログ。
- 値: （仮の値、#473） を付けた値は暫定の初期値で、比較の結果で見直します。

## 仕様が分かれた点の決定

| 論点 | 決定 | 退けた案と理由 |
| --- | --- | --- |
| `pure_supervised_policy` | `pure_policy` に統合します | 別個体にする案。学習信号（棋譜分類）と着手（argmax）が同じで、#473 の「実質同じ方式は統合」に当たります |
| 抽出系の評価器 | 1手読みの pure_evaluation に固定します | 強い探索器を使う案（#354）。抽出分布の差と探索の強さが混ざるためです。強い判定器は名前付き側の設定にします |
| `pure_tree` の学習 | 勝敗の統計だけを使います | UCT補正を加える案。pure_mcts_uct と同じになるためです |
| `pure_cfr` の範囲 | 現局面の浅い部分木に限ります | 全ゲーム木や局面抽象化の学習。将棋では大きすぎ、抽象化の設計が別の研究になるためです |
| `pure_meta_learning` の方式 | Reptile | MAML。二階微分の実装と計算量が増えるためです |
| `pure_q_learning` の表現 | 線形近似 | 表形式。将棋の局面は再訪が少なく、学習が進まないためです |

## pure_minimax

- 群: 探索と評価。表示名: Tomiya minimax AI。Registry ID: `pure_minimax`
- 目的: 固定深さの全幅探索の基準。
- 着手: 合法手を全列挙し、negamaxで固定深さ2を読む（仮の値、#473）。葉は pure_evaluation の評価。
- 学習: なし。
- 比較対象: pure_alpha_beta、pure_evaluation。
- 固有の評価と試験: 小木の正解値との一致、node数。

## pure_alpha_beta

- 群: 探索と評価。表示名: Tomiya alpha beta AI。Registry ID: `pure_alpha_beta`
- 目的: 枝刈りだけを加えた基準。
- 着手: pure_minimax と同じ葉評価・深さに alpha-beta 枝刈りを加える。手順の並びはCoreの生成順。
- 学習: なし。
- 比較対象: pure_minimax。
- 固有の評価と試験: 固定深さで根値と選択手が pure_minimax と一致し、node数が増えない。

## pure_mcts_uct

- 群: 探索と評価。表示名: Tomiya mcts uct AI。Registry ID: `pure_mcts_uct`
- 目的: 学習なしのMCTSの基準。
- 着手: UCB `Q+c*sqrt(ln N/n)`、c=1.4（仮の値、#473）。未訪問を優先し、一様rolloutは256手で引き分け打切り（仮の値、#473）。根の訪問数最大を指す。
- 学習: なし。
- 比較対象: pure_flat_monte_carlo、pure_mcts_puct。
- 固有の評価と試験: 固定seedの再現、1手詰み局面の選択、simulation数。

## pure_mcts_puct

- 群: 探索と評価。表示名: Tomiya mcts puct AI。Registry ID: `pure_mcts_puct`
- 目的: 固定priorを使うPUCTの基準。
- 着手: `Q+c*P*sqrt(N)/(1+n)`、c=1.5（仮の値、#473）。priorは合法手で再正規化し、根の訪問数最大を指す。
- 学習: 固定したPolicy/Value（pure_policy_value と同じモデル）。自己対局はしない。
- 比較対象: pure_policy_value、pure_alphazero。
- 固有の評価と試験: priorの和が1、prior一様との比較。

## pure_proof_number_search

- 群: 探索と評価。表示名: Tomiya proof number search AI。Registry ID: `pure_proof_number_search`
- 目的: 勝敗の証明探索の基準。
- 着手: ORは証明数min・反証数sum、ANDは逆。詰みを証明した手を指す。node予算内に証明できなければ pure_evaluation の手を指す。
- 学習: なし。
- 比較対象: pure_alpha_beta（詰み局面）。
- 固有の評価と試験: 詰将棋fixtureの解と証明checker、未証明時のfallback。

## pure_evaluation

- 群: 探索と評価。表示名: Tomiya evaluation AI。Registry ID: `pure_evaluation`
- 目的: 手作り静的評価だけの基準。
- 着手: 合法な後継局面を共通の固定評価（駒価値と持ち駒。重みはversion固定）で1回ずつ評価し、最大を指す。同点はseed。
- 学習: なし。
- 比較対象: pure_uniform_random。
- 固有の評価と試験: 固定局面の期待手、評価の符号反転。#206 の探索付きAIとは別個体。

## pure_random_avoid

- 群: 探索と評価。表示名: Tomiya random avoid AI。Registry ID: `pure_random_avoid`
- 目的: 悪手除外だけを持つランダムの基準。
- 着手: 最善の評価との差が閾値以内の合法手から一様に選ぶ。閾値は歩3枚分（仮の値、#473）。候補が空なら差が最小の手。詳細は {link(207)} を優先する。
- 学習: なし。
- 比較対象: pure_uniform_random、pure_epsilon_greedy。
- 固有の評価と試験: 除外集合のfixture、候補が空の場合。

## pure_tree

- 群: 探索と評価。表示名: Tomiya tree AI。Registry ID: `pure_tree`
- 目的: 永続木の統計だけで指す基準。
- 着手: 現局面の履歴keyのnodeから、平均値が最大の訪問済みedgeを指す。空木や未知局面は一様。
- 学習: 対局後に訪問数と勝敗を加算する。保存形式は [Pure Tree v1](../ai/tree/PURE_TREE_V1.md)（[#12](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/12)）。
- 比較対象: pure_uniform_random、pure_mcts_uct。
- 固有の評価と試験: 保存と再読込、空木fallback。

## pure_policy

- 群: 学習の基準。表示名: Tomiya policy AI。Registry ID: `pure_policy`
- 目的: 教師あり分類のPolicyだけの基準。
- 着手: 合法maskをかけたlogitの最大を指す。同点はseed。
- 学習: 棋譜の着手を教師にした交差エントロピー。対局単位で分割し、自己生成と外部棋譜を区別する。pure_supervised_policy を統合。
- 比較対象: pure_value、pure_policy_value。
- 固有の評価と試験: top-1／top-5一致率、合法mask。

## pure_value

- 群: 学習の基準。表示名: Tomiya value AI。Registry ID: `pure_value`
- 目的: Valueだけの基準。
- 着手: 各合法後継のvalueを手番反転し、最大を指す。
- 学習: 対局結果への回帰。
- 比較対象: pure_policy、pure_td_lambda。
- 固有の評価と試験: 較正誤差、符号反転。

## pure_policy_value

- 群: 学習の基準。表示名: Tomiya policy value AI。Registry ID: `pure_policy_value`
- 目的: 探索しないPolicy+Valueの基準。
- 着手: policy上位8手（仮の値、#473）の後継をvalueで評価し、最大を指す。
- 学習: policyは着手分類、valueは結果回帰の固定モデル。
- 比較対象: pure_policy、pure_value、pure_mcts_puct。
- 固有の評価と試験: 候補が8手未満の場合、推論回数。

## pure_td_lambda

- 群: 学習の基準。表示名: Tomiya td lambda AI。Registry ID: `pure_td_lambda`
- 目的: TD(λ)の基準。
- 着手: 学習したvalueで pure_value と同じ1手選択。
- 学習: 自己対局でeligibility traceを使う。λ=0.7、学習時の探索ε=0.1（仮の値、#473）。終局でtraceをreset。
- 比較対象: pure_value（結果回帰）。
- 固有の評価と試験: λ=0とλ=1の小例、手番符号。

## pure_q_learning

- 群: 学習の基準。表示名: Tomiya q learning AI。Registry ID: `pure_q_learning`
- 目的: off-policyのQ学習の基準。
- 着手: 合法手のQ最大を指す。表ではなく線形近似（局面と手の特徴）。
- 学習: target `r - γ max Q(s',a')`（相手手番なので符号反転）。γ=1。
- 比較対象: pure_sarsa、pure_dqn。
- 固有の評価と試験: 小木で最適Qへの収束。

## pure_sarsa

- 群: 学習の基準。表示名: Tomiya sarsa AI。Registry ID: `pure_sarsa`
- 目的: on-policyのTD学習の基準。
- 着手: pure_q_learning と同じ特徴と近似で、合法手のQ最大を指す。
- 学習: target は実際に選んだ次の手のQ。episode内は方策固定。
- 比較対象: pure_q_learning。
- 固有の評価と試験: targetが次手のQであること。

## pure_dqn

- 群: 学習の基準。表示名: Tomiya dqn AI。Registry ID: `pure_dqn`
- 目的: 深層Q学習の基準。
- 着手: 合法mask付きQ headの最大を指す。
- 学習: replay buffer、target network、終局mask。
- 比較対象: pure_q_learning。
- 固有の評価と試験: mask、target更新周期、checkpoint再開。

## pure_reinforce

- 群: 学習の基準。表示名: Tomiya reinforce AI。Registry ID: `pure_reinforce`
- 目的: Monte Carlo方策勾配の基準。
- 着手: 合法mask後の方策。対局ではargmax、学習では抽出。
- 学習: 対局の結果×log方策の勾配。baselineなしを初期設定にする。
- 比較対象: pure_actor_critic、pure_ppo。
- 固有の評価と試験: 小木でのreturn符号。

## pure_actor_critic

- 群: 学習の基準。表示名: Tomiya actor critic AI。Registry ID: `pure_actor_critic`
- 目的: advantage actor-criticの基準。
- 着手: pure_reinforce と同じ方策推論。
- 学習: criticはTD target、actorはadvantage。entropy係数0.01（仮の値、#473）。
- 比較対象: pure_reinforce、pure_ppo。
- 固有の評価と試験: advantageの符号、2つの損失。

## pure_ppo

- 群: 学習の基準。表示名: Tomiya ppo AI。Registry ID: `pure_ppo`
- 目的: PPO(clip)の基準。
- 着手: pure_reinforce と同じ方策推論。
- 学習: 固定rollout batch、GAE、clip ε=0.2（仮の値、#473）、合法mask。
- 比較対象: pure_actor_critic。
- 固有の評価と試験: 比率のclip fixture。

## pure_cfr

- 群: 学習の基準。表示名: Tomiya cfr AI。Registry ID: `pure_cfr`
- 目的: 反実仮想regret最小化の基準。
- 着手: 現局面から深さ4の部分木（仮の値、#473）で regret matching を反復し、根の平均戦略の最大を指す。葉は pure_evaluation の評価。
- 学習: 事前学習なし。
- 比較対象: pure_minimax。
- 固有の評価と試験: 小さな行列ゲームで平均戦略が均衡に近づく。

## pure_muzero

- 群: 学習の基準。表示名: Tomiya muzero AI。Registry ID: `pure_muzero`
- 目的: 学習した潜在モデルで計画する基準。
- 着手: 潜在状態のMCTS。根だけはCoreの合法手でmaskする。[#221](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/221) を優先する。
- 学習: representation・dynamics・predictionを報酬、value、policyのunroll損失で学習。
- 比較対象: pure_alphazero。
- 固有の評価と試験: unroll損失、潜在探索の合法性（根）。

## pure_alphazero

- 群: 学習の基準。表示名: Tomiya alphazero AI。Registry ID: `pure_alphazero`
- 目的: 自己対局のPolicy/ValueとMCTSの基準。
- 着手: PUCTの根の訪問数最大を指す。
- 学習: 自己対局の訪問分布と終局結果を教師にする。
- 比較対象: pure_mcts_puct、pure_expert_iteration。
- 固有の評価と試験: 世代の昇格判定（先後ペア）。

## pure_expert_iteration

- 群: 学習の基準。表示名: Tomiya expert iteration AI。Registry ID: `pure_expert_iteration`
- 目的: 探索教師と方策の反復の基準。
- 着手: student方策の合法手argmax（対局では探索しない）。
- 学習: 固定深さのalpha-betaを教師にして生成し、studentを学習し、次の教師の評価に使う。
- 比較対象: pure_policy、pure_alphazero。
- 固有の評価と試験: 教師との一致率、世代ごとの勝率。

## pure_nnue

- 群: 学習の基準。表示名: Tomiya nnue AI。Registry ID: `pure_nnue`
- 目的: 差分更新ニューラル評価の基準。
- 着手: NNUE評価を葉にした固定深さalpha-beta（pure_alpha_beta と同じ深さ）。[#244](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/244) を優先する。
- 学習: 教師局面の評価値と結果への回帰。整数量子化して推論。
- 比較対象: pure_alpha_beta、pure_evaluation。
- 固有の評価と試験: 差分更新と全再計算の一致。

## pure_continual_learning

- 群: 研究手法の基準。表示名: Tomiya continual learning AI。Registry ID: `pure_continual_learning`
- 目的: 忘却を抑える追加学習の基準。
- 着手: pure_policy_value と同じ推論。
- 学習: 時系列batchに reservoir replay を混ぜる（比率0.5（仮の値、#473））。
- 比較対象: replayなしの追加学習。
- 固有の評価と試験: 旧heldoutの忘却量。

## pure_decision_transformer

- 群: 研究手法の基準。表示名: Tomiya decision transformer AI。Registry ID: `pure_decision_transformer`
- 目的: return条件付き系列方策の基準。
- 着手: 目標returnを勝ちに固定し、(return, 局面, 手)の因果列から合法mask付きで次の手を指す。
- 学習: 棋譜のoffline系列学習。
- 比較対象: pure_policy。
- 固有の評価と試験: 目標returnを変えた時の手の変化。

## pure_trajectory_transformer

- 群: 研究手法の基準。表示名: Tomiya trajectory transformer AI。Registry ID: `pure_trajectory_transformer`
- 目的: 軌跡を生成して計画する基準。
- 着手: 幅8・長さ4手の系列beam search（仮の値、#473）。生成手はCoreで再生して合法なものだけ残し、根の手を選ぶ。
- 学習: 棋譜系列の自己回帰。
- 比較対象: pure_decision_transformer。
- 固有の評価と試験: 違法な生成手を捨てること。

## pure_episodic_memory

- 群: 研究手法の基準。表示名: Tomiya episodic memory AI。Registry ID: `pure_episodic_memory`
- 目的: 過去局面の記憶を引く基準。
- 着手: 同一の履歴keyの結果集計を使い、無ければ局面embeddingの近傍8件（仮の値、#473）の結果で手を選ぶ。記憶が無ければ pure_evaluation。
- 学習: 対局後に追記する（対局中は固定）。
- 比較対象: pure_evaluation、pure_knn。
- 固有の評価と試験: 記憶の版、未知局面fallback。

## pure_information_gain_search

- 群: 研究手法の基準。表示名: Tomiya information gain search AI。Registry ID: `pure_information_gain_search`
- 目的: 不確実性を減らす探索の基準。
- 着手: 5個のvalue ensemble（仮の値、#473）の分散が大きい枝を先に展開し、根はensemble平均の最大を指す。
- 学習: bootstrapで5個のvalueを学習。
- 比較対象: pure_alpha_beta、pure_uncertainty_random。
- 固有の評価と試験: 同じnode予算で分散の減少量。

## pure_meta_learning

- 群: 研究手法の基準。表示名: Tomiya meta learning AI。Registry ID: `pure_meta_learning`
- 目的: 少数対局で適応する基準。
- 着手: 適応後の固定モデルで pure_policy_value の推論。
- 学習: 相手と局面の課題ごとにsupport/queryを分け、Reptileで外側を更新する。
- 比較対象: 適応なしの pure_policy_value。
- 固有の評価と試験: 評価用課題を学習に入れないこと、適応前後の差。

## pure_novelty_search

- 群: 研究手法の基準。表示名: Tomiya novelty search AI。Registry ID: `pure_novelty_search`
- 目的: 新規性だけで進化させる基準。
- 着手: 進化で選んだ固定の評価重みで1手選択。
- 学習: 行動記述子（駒得、玉の移動、打ち駒の回数）のarchiveから近傍15件（仮の値、#473）の平均距離をfitnessにする。勝敗はfitnessにしない。
- 比較対象: pure_genetic_programming_evaluator。
- 固有の評価と試験: archiveの再現、多様性指標。

## pure_quality_diversity

- 群: 研究手法の基準。表示名: Tomiya quality diversity AI。Registry ID: `pure_quality_diversity`
- 目的: MAP-Elitesの基準。
- 着手: 全体で勝率が最大のeliteを固定して1手選択。
- 学習: 記述子のbinごとにeliteを保存し、変異で探索する。
- 比較対象: pure_novelty_search。
- 固有の評価と試験: 埋まったbin数とQD score。

## pure_successor_features_gpi

- 群: 研究手法の基準。表示名: Tomiya successor features gpi AI。Registry ID: `pure_successor_features_gpi`
- 目的: 後継特徴と一般化方策改善の基準。
- 着手: 複数方策の `psi(s,a)・w` の最大を取り、その最大の合法手を指す。
- 学習: 各方策のpsiをTDで学習し、wは報酬の回帰。
- 比較対象: pure_q_learning。
- 固有の評価と試験: 方策1個の場合にQと一致。

## pure_genetic_programming_evaluator

- 群: 研究手法の基準。表示名: Tomiya genetic programming evaluator AI。Registry ID: `pure_genetic_programming_evaluator`
- 目的: 式の進化で作る評価の基準。
- 着手: 進化した固定の式で合法後継を1手選択。
- 学習: 型付きAST、保護演算、交叉と変異。fitnessは固定相手との先後ペア成績。
- 比較対象: pure_evaluation。名前付きの不気味な種（[#319](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/319)）とは別個体。
- 固有の評価と試験: 式の保存と再読込、同じ式の同じ値。

## pure_uniform_random

- 群: 抽出分布の基準。表示名: Tomiya uniform random AI。Registry ID: `pure_uniform_random`
- 目的: 一様ランダムの基準。
- 着手: 合法手を一様に選ぶ。
- 学習: なし。
- 比較対象: 他の全個体の下限。
- 固有の評価と試験: 固定seed、頻度のχ²検定。

## pure_softmax_move_sampling

- 群: 抽出分布の基準。表示名: Tomiya softmax move sampling AI。Registry ID: `pure_softmax_move_sampling`
- 目的: 評価差に比例する抽出の基準。
- 着手: pure_evaluation の値を歩1枚分で割った尺度で `softmax(score/T)`、T=1（仮の値、#473）。安定化したlogsumexpを使う。
- 学習: なし。
- 比較対象: pure_rank_sampling、pure_epsilon_greedy。
- 固有の評価と試験: T→0がargmax、大きいTが一様に近づく。T<=0は設定エラー。

## pure_epsilon_greedy

- 群: 抽出分布の基準。表示名: Tomiya epsilon greedy AI。Registry ID: `pure_epsilon_greedy`
- 目的: 確率εで一様にする基準。
- 着手: 確率ε=0.1（仮の値、#473）で一様、それ以外は pure_evaluation の最大。
- 学習: なし。
- 比較対象: pure_uniform_random、pure_evaluation。
- 固有の評価と試験: ε=0とε=1の一致。

## pure_median_rank_random

- 群: 抽出分布の基準。表示名: Tomiya median rank random AI。Registry ID: `pure_median_rank_random`
- 目的: 順位の中央帯から選ぶ基準。
- 着手: 評価の降順で順位中央に近いK=min(5,N)手を一様に選ぶ。[#354](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/354) の順位中央値に従う。
- 学習: なし。
- 比較対象: pure_median_score_random。
- 固有の評価と試験: 偶数N、同点、N<5。

## pure_median_score_random

- 群: 抽出分布の基準。表示名: Tomiya median score random AI。Registry ID: `pure_median_score_random`
- 目的: 評価値の中央帯から選ぶ基準。
- 着手: 評価値の中央値との距離が小さいK=min(5,N)手を一様に選ぶ。
- 学習: なし。
- 比較対象: pure_median_rank_random。
- 固有の評価と試験: 歪んだ分布で順位版と異なる集合になる。

## pure_topk_random

- 群: 抽出分布の基準。表示名: Tomiya topk random AI。Registry ID: `pure_topk_random`
- 目的: 上位K手の一様抽出の基準。
- 着手: 評価の上位K=5手（仮の値、#473）を一様に選ぶ。
- 学習: なし。
- 比較対象: pure_softmax_move_sampling。
- 固有の評価と試験: K=1とK=全手。

## pure_rank_sampling

- 群: 抽出分布の基準。表示名: Tomiya rank sampling AI。Registry ID: `pure_rank_sampling`
- 目的: 順位に依存する分布の基準。
- 着手: 順位rの重み1/rを正規化して抽出する。
- 学習: なし。
- 比較対象: pure_softmax_move_sampling。
- 固有の評価と試験: 同点は同じ重み、評価尺度を変えても分布が同じ。

## pure_uncertainty_random

- 群: 抽出分布の基準。表示名: Tomiya uncertainty random AI。Registry ID: `pure_uncertainty_random`
- 目的: 不確実性に比例する抽出の基準。
- 着手: 5個のvalue ensemble（仮の値、#473）の後継評価の分散を重みにする。全て0なら一様。
- 学習: pure_information_gain_search と同じensemble。
- 比較対象: pure_uniform_random。
- 固有の評価と試験: 分散0のfixture。

## pure_random_branch_point

- 群: 抽出分布の基準。表示名: Tomiya random branch point AI。Registry ID: `pure_random_branch_point`
- 目的: 分岐点だけをランダムにする基準。
- 着手: 固定深さ3の読み筋（仮の値、#473）を作り、seedで選んだ1plyの分岐を上位3手（仮の値、#473）の一様抽出に置き換えて、再探索した根の手を指す。根そのものの抽出は別（pure_topk_random）。
- 学習: なし。
- 比較対象: pure_alpha_beta、pure_topk_random。
- 固有の評価と試験: 分岐plyの記録、同じseedで同じ分岐。
