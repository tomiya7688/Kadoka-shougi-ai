# 第1次 Tomiya AI リーグ 参加者名簿

- 状態: 現行
- 最終確認日: 2026-12-18

## 要約

第1次リーグの参加者は、名前付きAI 101 体と、名前なし手法単体AI 59 体です。この名簿は、Issue の一覧から作った作業用の一覧です。名前付きAIは、一覧の作成時点でタイトルだけから判定しており、本文での確認が済んでいません。名前なしAIは、まだ実装されていないため、実装が完了するまでリーグに入れません。

## 名前付きAI（101体）

| 名前                    | 種別                 | 参照Issue                                                                                       | 目的（タイトルからの判断）                                                       |
| --------------------- | ------------------ | --------------------------------------------------------------------------------------------- | ------------------------------------------------------------------- |
| おばけのヒイラギ              | 特殊目的型（本文未確認）       | #470                                                                                          | 間違った駒の移動規則を信じる公式AI                                                  |
| 川のおばけ きらりちゃん          | 学習あり               | #469                                                                                          | 戦局の流れを直感で読む軽量Policy型公式AI                                            |
| 夜のおばけ なな              | 特殊目的型（本文未確認）       | #467                                                                                          | 昼夜周期で駒のおでかけと帰宅を繰り返す公式AI                                             |
| 言霊の毒の沼                | 学習あり               | #445                                                                                          | 論理合成・帰納論理学習による完全説明可能な公式AI                                           |
| 誰も知らないせかい             | 学習あり・探索型           | #444                                                                                          | DiffuSearch / 離散拡散による未来局面の暗黙探索を極める公式AI                              |
| 賢者メリースライム             | 統合型（Meta-AI）       | #443, #74, #73, #56, #55, #16                                                                 | 全公式AIの成果を選択的に統合する最強志向Meta-AI                                        |
| 誰かのメモ帳                | 学習あり               | #441                                                                                          | Go-Exploreによる局面アーカイブ・再訪・未踏戦略開拓を主軸とする公式AI                            |
| 長老ピヨル                 | 学習あり               | #440                                                                                          | 古典的Fuzzy Logicと経験知識の蓄積で局面を判断する公式AI                                  |
| 桐川南                   | 学習あり・探索型           | #439                                                                                          | Bonanza Methodによる探索連動型評価関数学習を極める強豪公式AI                              |
| 数学者エレメンダール            | 探索型・統合型            | #436                                                                                          | Proof-Number MCTSで統計的探索と勝敗証明を融合する強豪公式AI                             |
| 龍門の三姉妹                | 探索型                | #435                                                                                          | M2CTS / Mixture-of-Experts MCTSで専門家を探索木内で活用する公式AI                   |
| 永遠に伸びるじゃがいもの芽         | 学習あり・探索型           | #433                                                                                          | MCTS探索式そのものを継続生成・進化させるSymbolic Search公式AI                           |
| 松本陽菜生徒会長              | 特殊目的型              | #419                                                                                          | 強い評価関数へ異議申立てし再評価で結論を覆すAdversarial Re-evaluation公式AI                 |
| どこか物憂げな少女             | 特殊目的型（本文未確認）       | #418                                                                                          | 戦略仮説を立て自ら反証し続けるHypothesis–Falsification公式AI                         |
| 地底探索機                 | 探索型                | #416                                                                                          | Rust高速幅優先探索・Hash再利用・Persistent Search Cacheで時間予算を掘り尽くす公式AI          |
| トレンド-マシン              | 特殊目的型（本文未確認）       | #415                                                                                          | 対戦相手が同一局面で最後に指した手を記憶・模倣するPersistent Recency AI                      |
| ちょっといい頭脳              | 特殊目的型（本文未確認）       | #414                                                                                          | 現在局面だけを異常に深く考えるPresent-Only Static Reasoner公式AI                     |
| 将棋打ちのJS               | 特殊目的型              | #412                                                                                          | JavaScriptだけでブラウザ上を走る超軽量評価関数公式AI                                    |
| 私だけの王子様               | 特殊目的型（本文未確認）       | #410                                                                                          | 王手をかけられる未来そのものを全力で避けるCheck-Avoidance公式AI                            |
| 図書委員のリンネ              | 探索型                | #406                                                                                          | 探索知識を大量生成・収蔵・再利用し評価関数まで育てるPersistent Library AI                     |
| ブザービーター               | 特殊目的型（本文未確認）       | #405                                                                                          | 勝敗とは独立に「ゲームを終わらせること」を評価するTermination AI                             |
| 案山子のユキナ               | 学習あり・統合型           | #404                                                                                          | CNNの盤面形状とGNNの関係表現を融合する強豪Hybrid AI                                   |
| 熊のリン                  | 学習あり               | #403                                                                                          | 利き・守り・長距離線を明示的graphとして学ぶ純GNN公式AI                                    |
| 魔女ヒヒル                 | 学習あり・統合型           | #402                                                                                          | CNNの局所表現と81升Global Attentionを融合する強豪Hybrid AI                        |
| おばけのゆゆる君              | 学習あり               | #401                                                                                          | GhostNetの冗長feature生成を活かす超軽量Policy/Value公式AI                         |
| リリカルスライム              | 学習あり・探索型           | #400                                                                                          | MobileNetの超軽量推論を大量探索へ変換するSearch-First公式AI                           |
| 山の上のプロペラスライム          | 学習あり               | #399                                                                                          | EfficientNet系MBConvを将棋盤向けに最適化する高効率強豪AI                              |
| ウィードスライム              | 学習あり               | #398                                                                                          | ConvNeXt系modern ConvNetを全力で強くする公式AI                                 |
| 泉のクリスタルスライム           | 学習あり               | #397                                                                                          | ResNet系Policy/Valueモデルを全力で強くする公式AI                                  |
| メタルスライムのロム            | 特殊目的型（本文未確認）       | #395                                                                                          | 逃げて守り、殴り合いそのものを避けるDisengagement AI                                  |
| ボウケンシャA               | 特殊目的型（本文未確認）       | #394                                                                                          | HP / MP / Skillで持ち時間を資源管理する公式AI                                     |
| Who is your father？   | 学習あり               | #393                                                                                          | 純粋な遺伝的アルゴリズムだけで世代交代しChampionを作る公式AI                                 |
| あの日見た灯火はもうここにはない      | 特殊目的型（本文未確認）       | #392                                                                                          | 情報を意図的に忘却して判断の頑健性と依存性を測る公式AI                                        |
| 命絆                    | 特殊目的型（本文未確認）       | #391                                                                                          | 小さな方策生物が繁殖・淘汰・突然変異・共生する生態系AI                                        |
| 震度レーダー                | 特殊目的型（本文未確認）       | #390                                                                                          | 仮想摂動で盤面の断層・脆弱点・連鎖崩壊を探す地質調査AI                                        |
| エッグラ銀行                | 特殊目的型（本文未確認）       | #389                                                                                          | 現在の損失を「借金」として発行し将来の返済計画で採算を取る公式AI                                   |
| 十字架のロザリオ              | 特殊目的型（本文未確認）       | #388                                                                                          | 事故後の復旧可能性を「保険」として評価する公式AI                                           |
| 運命の案内人                | 特殊目的型（本文未確認）       | #387                                                                                          | 相手の望ましい未来の前提条件を逆算し因果鎖を破壊する公式AI                                      |
| かたいやつ                 | 学習あり＋探索型（防御特化）     | #380, #379, #300, #299, #298, #297, #201, #200, #199, #198, #72, #71, #70, #54, #53, #52, #15 | 「負けない > 勝つ > 相手に判断を要求する」を目的とする防御特化AI（悪手検出・Risk Search）              |
| 大工の血税                 | 特殊目的型（本文未確認）       | #377                                                                                          | 障害物と工事費を見ながらダイクストラ法で相手玉への攻撃路を建設する公式AI                               |
| 逃げるは恥だが役に立つ           | 特殊目的型（本文未確認）       | #376                                                                                          | 相手の最も怖い反撃を過大評価して逃げる「臆病者」公式AI                                        |
| 諸葛亮二世                 | 特殊目的型（本文未確認）       | #375                                                                                          | 一度立てた作戦を継続し計画変更にコストを課す一貫性公式AI                                       |
| 若者よ、前だけ向いて歩け          | 特殊目的型（本文未確認）       | #374                                                                                          | 未来の最大後悔を最小化するMinimax Regret公式AI                                     |
| 流砂の番人                 | 特殊目的型（本文未確認）       | #372                                                                                          | 「試合の流れ」を信じてオカルト打ちするHistory/Momentum公式AI                             |
| 未来人                   | 特殊目的型（本文未確認）       | #371                                                                                          | 遠い未来で回収される「伏線手」を評価する長期Delayed-Credit公式AI                            |
| Gaka                  | 特殊目的型（本文未確認）       | #370                                                                                          | 将棋盤をキャンバスとして「良い絵」になる盤面を描く公式AI                                       |
| シーソー                  | 特殊目的型（本文未確認）       | #369                                                                                          | 盤面の左右対称性を追求し崩れた均衡を修復する公式AI                                          |
| 音楽AI                  | 特殊目的型（本文未確認）       | #362                                                                                          | 棋譜を音楽へ変換し「良い曲になる手」を選ぶ公式AI                                           |
| スタティックマシン             | 特殊目的型（本文未確認）       | #360                                                                                          | 着手前後の盤面状態変化量を最小化する公式AI                                              |
| ダイナミックマシン             | 特殊目的型（本文未確認）       | #359                                                                                          | 着手前後の盤面状態変化量を最大化する公式AI                                              |
| ノットマイナス               | 探索型                | #358                                                                                          | ランダム順に探索し最初の評価値0以上の手を即採用する公式AI                                      |
| 鳴                     | 特殊目的型（本文未確認）       | #357                                                                                          | 駒の成り・敵陣侵入・成駒連鎖を重視するPromotion特化公式AI                                  |
| 一揆千日                  | 特殊目的型（本文未確認）       | #356                                                                                          | 先手は正統派で勝ち、後手は千日手を徹底追求する先後非対称公式AI                                    |
| Median-Band Random AI | 探索型                | #354                                                                                          | 強い探索器で評価中央値付近の5手を抽出しランダム着手する公式AI                                    |
| 猫の手                   | 特殊目的型              | #353                                                                                          | ランダムに拾った少数候補の中だけ本気で最善手を選ぶ公式AI                                       |
| リーグデータベースマイナー         | 探索型                | #351                                                                                          | リーグ最少頻度の合法手を掘り続けるCoverage探索公式AI                                     |
| 最後の生娘                 | 特殊目的型（本文未確認）       | #350                                                                                          | 滅多に指されない手から未踏のゲーム木を開拓する希少手志向公式AI                                    |
| 空中庭園ロールランド            | 特殊目的型（本文未確認）       | #349                                                                                          | 角換わり腰掛け銀を局所最強まで研究する正統派公式AI                                          |
| ハイパーアルコール             | 特殊目的型              | #348                                                                                          | 鬼殺しを対策済み現代AI相手に極限修復するOddball公式AI                                    |
| 今年は不作だなあ              | 特殊目的型              | #347                                                                                          | 稲庭戦法を現代AIで本気で再研究するOddball公式AI                                       |
| リーグデータベースインデックス       | 特殊目的型（本文未確認）       | #346                                                                                          | 全リーグ棋譜から平均的な手を指す集合平均公式AI                                            |
| リーグデータベースゴー           | 特殊目的型（本文未確認）       | #345                                                                                          | 全リーグ棋譜を集合記憶として直接参照する公式AI                                            |
| ゆっくりこっくりカタツムリ         | 特殊目的型（本文未確認）       | #344                                                                                          | 勝率を守りながら長期戦で相手の得意領域を抜ける公式AI                                         |
| 特急レモン号                | 特殊目的型（本文未確認）       | #343                                                                                          | 勝率を守りながら勝利までの時間を最短化する速度最適化公式AI                                      |
| フンコロガシ                | 特殊目的型              | #342                                                                                          | 間宮久夢流を現代AIで極限研究する入玉特化Oddball公式AI                                    |
| 夕焼けガニ                 | 特殊目的型（本文未確認）       | #341                                                                                          | カニカニ銀を局所最強まで研究し尽くす定石特化公式AI                                          |
| 隣の席の秋沢愛菜              | 特殊目的型（本文未確認）       | #340                                                                                          | 箱入り娘の閉鎖安全圏・逃走自由度を極端に専門化する公式AI                                       |
| 炭素呼吸                  | 特殊目的型（本文未確認）       | #339                                                                                          | ダイヤモンド美濃の結晶構造・守備資源配分を極端に専門化する公式AI                                   |
| 地下鉄言霊線                | 特殊目的型（本文未確認）       | #338                                                                                          | 地下鉄飛車の路線・転線・攻撃出口を極端に専門化する公式AI                                       |
| たつまき                  | 特殊目的型              | #337                                                                                          | かまいたち戦法領域を極端に専門化する定石特化公式AI                                          |
| 探索者                   | 探索型                | #335                                                                                          | 思考・探索・行動のすべてを技能判定するTRPG型公式AI                                        |
| 司法裁判所                 | 特殊目的型（本文未確認）       | #333                                                                                          | Worker・Explainer・Criticの敵対的3層審理で着手を検証する公式AI                         |
| 危ない筋肉                 | 学習あり               | #331                                                                                          | 潜在World Modelでルールを身体的に覚えながら未知ゲームで強くなる公式AI                           |
| 愉快なヒーロー               | 学習あり               | #330                                                                                          | 明示Rule Beliefを構築しながら未知ゲームで強くなる公式AI                                  |
| 新幹線トビウオ               | 探索型                | #327                                                                                          | 自分の将来探索を単純化し持ち時間を温存するSelf-Simplification公式AI                        |
| 迷宮の入口                 | 探索型                | #326                                                                                          | 負けない範囲で局面複雑性と相手探索負荷を最大化する公式AI                                       |
| 酒酔いアメーバ               | 特殊目的型（本文未確認）       | #325                                                                                          | 自軍の駒数を増殖させることを重視するMaterial-Count公式AI                                |
| アリの巣                  | 学習あり               | #324                                                                                          | 物理エンジン上の進化するアリ集団で合法手の餌を選ぶSwarm公式AI                                  |
| あなたはhejkrfikfですか？     | 特殊目的型（本文未確認）       | #322                                                                                          | 合法手を順番にYes/No判定して最初に受理した手を指すSequential Accept/Reject公式AI            |
| Doorsへようこそ            | 学習あり               | #320                                                                                          | 手作り評価を極力排し巨大Neural Networkの算術だけで勝ちに行く公式AI                           |
| 不気味な種                 | 学習あり               | #319                                                                                          | 評価関数そのものを自己合成・進化させて勝ちに行くSymbolic Evaluation公式AI                     |
| タダシサノウタ               | 特殊目的型              | #318                                                                                          | 合法/違法フィードバックだけから将棋ルールを重みに獲得する公式AI                                   |
| 神意ゼミの劣等生 ユナ           | 学習あり               | #316                                                                                          | Privileged Teacher → Deployable Studentで特権知識を実戦AIへ圧縮するKadoka公式AI    |
| ヒトモドキ                 | 学習あり               | #315                                                                                          | Transformer / Game Sequence Modelで対局履歴を理解するKadoka公式AI               |
| ピピ、ガガガ...ポカン          | 学習あり               | #314                                                                                          | Retrieval-Augmented / Episodic Memoryで経験を検索・再利用するKadoka公式AI         |
| だから僕は将棋をやめた           | 学習あり・探索型           | #313                                                                                          | Expert Iterationで探索と学習を反復強化するKadoka公式AI                             |
| エゴギターマシーン             | 学習あり・探索型           | #312                                                                                          | Gumbel AlphaZero系の少量探索効率を極限まで高めるKadoka公式AI                          |
| トレーニングセンターのライムちゃん     | 特殊目的型（本文未確認）       | #310                                                                                          | Failure-driven / Adversarial Learningで弱点を潰し続けるKadoka公式AI            |
| 涙のハートゴーレム             | 学習あり               | #309                                                                                          | CFR / Deep CFR + Counterfactual Learningで最高クラスを目指すKadoka公式AI        |
| 真昼のほうき星               | 学習あり               | #308                                                                                          | Distributional Value + Risk-aware Decisionで最高クラスの実戦強度を目指すKadoka公式AI |
| トラップネズミ               | 特殊目的型（本文未確認）       | #307                                                                                          | Opponent Modeling + Safe Exploitationで実戦強度を追求するKadoka公式AI           |
| 雪の村の死神ユキムラ            | 学習あり・探索型           | #305                                                                                          | NNUE系高速評価 + 強化Alpha-Betaで強さを追求するKadoka公式AI                          |
| 砂漠のおてんば姫              | 学習あり               | #304                                                                                          | Student of Games思想を主軸に強さを追求するKadoka公式AI                             |
| まだない世界                | 学習あり               | #301                                                                                          | World Model + Planningを主軸に強さを追求するKadoka公式AI                         |
| おばけ かどか               | 特殊目的型（本文未確認）       | #216                                                                                          | 不完全な盤面認識とKadoka Brainで「ここ」と指す超軽量AIを設計・実装する                          |
| RandomAvoid           | 特殊目的型              | #207                                                                                          | 悪手回避強度付きランダムAIを対戦データ生成エージェントとして設計・実装する                              |
| おばけ まる                | 特殊目的型（本文未確認）       | #203                                                                                          | 不完全な局所推論で指す intentionally weak Obake AI を設計・実装する                    |
| 番犬ヌーヌー                | 特殊目的型              | #202                                                                                          | 特定定跡・局面領域へ特化するOpening Territory AIを設計する                             |
| つめるやつ                 | 探索型（詰み・寄せ特化）       | #190, #191, #192, #193, #194, #195, #196                                                      | 独立した寄せ・必至・詰み特化AI                                                    |
| 湯のみコウモリ               | 学習あり（経路付き）         | #75, #58, #57, #17                                                                            | 経路履歴つきの候補評価と統計更新で学ぶAI                                               |
| 公式モデル                 | 学習あり（Self-play学習系） | #69, #51, #50, #14                                                                            | Self-play→Train→Evaluate→Promoteで育てる基準モデル                           |

## 名前なし手法単体AI（59体、未実装）

| 識別子                                  | 名前（提案）                                  |
| ------------------------------------ | --------------------------------------- |
| `pure_continual_learning`            | Tomiya continual learning AI            |
| `pure_decision_transformer`          | Tomiya decision transformer AI          |
| `pure_trajectory_transformer`        | Tomiya trajectory transformer AI        |
| `pure_episodic_memory`               | Tomiya episodic memory AI               |
| `pure_information_gain_search`       | Tomiya information gain search AI       |
| `pure_meta_learning`                 | Tomiya meta learning AI                 |
| `pure_novelty_search`                | Tomiya novelty search AI                |
| `pure_quality_diversity`             | Tomiya quality diversity AI             |
| `pure_successor_features_gpi`        | Tomiya successor features gpi AI        |
| `pure_uniform_random`                | Tomiya uniform random AI                |
| `pure_softmax_move_sampling`         | Tomiya softmax move sampling AI         |
| `pure_epsilon_greedy`                | Tomiya epsilon greedy AI                |
| `pure_genetic_programming_evaluator` | Tomiya genetic programming evaluator AI |
| `pure_minimax`                       | Tomiya minimax AI                       |
| `pure_alpha_beta`                    | Tomiya alpha beta AI                    |
| `pure_mcts_uct`                      | Tomiya mcts uct AI                      |
| `pure_mcts_puct`                     | Tomiya mcts puct AI                     |
| `pure_proof_number_search`           | Tomiya proof number search AI           |
| `pure_evaluation`                    | Tomiya evaluation AI                    |
| `pure_policy`                        | Tomiya policy AI                        |
| `pure_value`                         | Tomiya value AI                         |
| `pure_policy_value`                  | Tomiya policy value AI                  |
| `pure_tree`                          | Tomiya tree AI                          |
| `pure_random_avoid`                  | Tomiya random avoid AI                  |
| `pure_td_lambda`                     | Tomiya td lambda AI                     |
| `pure_q_learning`                    | Tomiya q learning AI                    |
| `pure_sarsa`                         | Tomiya sarsa AI                         |
| `pure_dqn`                           | Tomiya dqn AI                           |
| `pure_reinforce`                     | Tomiya reinforce AI                     |
| `pure_actor_critic`                  | Tomiya actor critic AI                  |
| `pure_ppo`                           | Tomiya ppo AI                           |
| `pure_supervised_policy`             | Tomiya supervised policy AI             |
| `pure_cfr`                           | Tomiya cfr AI                           |
| `pure_muzero`                        | Tomiya muzero AI                        |
| `pure_alphazero`                     | Tomiya alphazero AI                     |
| `pure_expert_iteration`              | Tomiya expert iteration AI              |
| `pure_nnue`                          | Tomiya nnue AI                          |
| `pure_median_rank_random`            | Tomiya median rank random AI            |
| `pure_median_score_random`           | Tomiya median score random AI           |
| `pure_topk_random`                   | Tomiya topk random AI                   |
| `pure_rank_sampling`                 | Tomiya rank sampling AI                 |
| `pure_uncertainty_random`            | Tomiya uncertainty random AI            |
| `pure_random_branch_point`           | Tomiya random branch point AI           |
| `pure_beam_search`                   | Tomiya beam search AI                   |
| `pure_flat_monte_carlo`              | Tomiya flat monte carlo AI              |
| `pure_decision_tree`                 | Tomiya decision tree AI                 |
| `pure_random_forest`                 | Tomiya random forest AI                 |
| `pure_gradient_boosting`             | Tomiya gradient boosting AI             |
| `pure_svm`                           | Tomiya svm AI                           |
| `pure_knn`                           | Tomiya knn AI                           |
| `pure_naive_bayes`                   | Tomiya naive bayes AI                   |
| `pure_best_first_search`             | Tomiya best first search AI             |
| `pure_ssstar`                        | Tomiya ssstar AI                        |
| `pure_simulated_annealing`           | Tomiya simulated annealing AI           |
| `pure_tabu_search`                   | Tomiya tabu search AI                   |
| `pure_cma_es`                        | Tomiya cma es AI                        |
| `pure_cross_entropy_method`          | Tomiya cross entropy method AI          |
| `pure_thompson_sampling`             | Tomiya thompson sampling AI             |
| `pure_exp3`                          | Tomiya exp3 AI                          |

## 関連

- [名前なし手法単体AIの構築キュー](PURE_TECHNIQUE_AI_QUEUE.md)
- [名前なしReference AIの個別設計](PURE_REFERENCE_AI_DESIGN.md)
