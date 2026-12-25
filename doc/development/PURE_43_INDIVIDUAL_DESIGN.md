# 名前なし43候補の個別設計（#473 の残り）

- 目的: 名前なしPure AIの第6次・第7次の43候補について、候補ごとの個別設計（目的・着手・学習・合法性・予算・比較対象・Registry ID・未決事項）を定めます。
- 状態: 草案（未承認。欠落リストの承認は主担当が行います）
- 最終確認日: 2026-12-25
- 関連: [名前なし43候補の実装着手仕様と共通契約（#493）](PURE_43_CANDIDATE_SPEC.md)、[名前なしReference AIの個別設計（#474〜#489）](PURE_REFERENCE_AI_DESIGN.md)、[名前なし手法単体AIの構築キュー](PURE_TECHNIQUE_AI_QUEUE.md)、[競技個体Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md)、[探索要求 Search Request v1](../specifications/SEARCH_REQUEST_V1.md)

> **この文書は日本語正本（canonical document）です。** 共通契約（Engine、Registry、学習と評価、実装の順序、完了条件）は [PURE_43_CANDIDATE_SPEC.md](PURE_43_CANDIDATE_SPEC.md) を正とし、この文書では重複して書きません。

## 要約

Issue #473 の第6次・第7次の43候補（維持13件、追加照合24件、復活6件）について、候補ごとに個別設計の節を書きます。各節は、Issue 本文の着手仕様を、目的・着手アルゴリズム・学習・合法性・予算・比較対象・Registry ID・未決事項に分けて書き直したものです。

既存の個別 Issue がある候補は、その番号を対象 Issue として書きます（#207、#354、#555〜#558、#206、#210 などとの照合）。統合の判定、Registry の `kind`・`layer`・`orchestrator_config_hash`、非学習型の `model_id`、各 preset の既定値は、本文の未決事項に書いた通り #493 で確定します。確定するまで、この文書の数値は提案値です。

## 共通の設計（43候補に共通）

- 入力: 局面と履歴（`SearchRequest`、履歴が必要な候補のみ `history_aware()` を `true`）。学習型は固定 checkpoint と固定特徴が加わります。
- 出力: 既存の `SearchResult`（`best_move`、`score_cp`、`nodes`、`depth`、`info`、`action`）だけを使います。新しいフィールドを追加しません（#498）。
- 合法性: 合法手は `generate_legal_moves`、終局は `adjudicate_terminal_position`、千日手は `adjudicate_repetition` だけで判定します。合法手違反はゼロです。
- 予算: `SearchLimits` の `time_limit`、`node_limit`、`depth_limit` を守ります。中断 API は #498 の決定を待ちます。
- 乱数: 乱数を使う候補は seed を `search_config_hash` に入れ、同じ seed で同じ着手になることを試験します。
- Registry: `family` と識別子は `pure_<手法>`。`kind`、`layer`、`orchestrator_config_hash` は #493 で決めます。
- 比較: 同一の特徴・データ・時間予算で、標準評価器（`pure_evaluation`）と同系統の baseline（`pure_alpha_beta`）を比べます。

## 候補ごとの個別設計

以下の番号は [PURE_43_CANDIDATE_SPEC.md](PURE_43_CANDIDATE_SPEC.md) の着手仕様の表の順です。

### 1. pure_minimax（#473。個別 Issue なし）

- 目的: 標準の固定深さ全幅 minimax を比較の基準にする。
- 着手: 深さ d まで全合法手を展開し、葉を静的評価で評価する。手番を反転する negamax で最大の手を選ぶ。枝刈りをしない。
- 学習: なし（探索専用）。
- 予算: `depth_limit` を d にする（d の提案値は 2、確定は #493）。
- 比較: `pure_alpha_beta` と、同じ評価器・同じ深さで根の評価値が一致することを確かめる。
- 統合: Negamax は本候補の等価実装として統合します（#473）。
- 未決: d の既定値（#493）。

### 2. pure_alpha_beta（#473。個別 Issue なし）

- 目的: αβ 枝刈りの効果を、`pure_minimax` と比べて測る。
- 着手: `pure_minimax` と同じ評価器と深さで、αβ 枝刈りを行う。PVS と NegaScout は preset として扱う。
- 学習: なし。
- 予算: `depth_limit`、`node_limit`。展開数を `nodes` に記録する。
- 比較: `pure_minimax` と根の評価値・着手が一致すること、node 数が減ることを記録する。
- 関連: [αβ探索 v1](../ai/tree/ALPHA_BETA_SEARCH_V1.md)。
- 未決: 手順の既定（move ordering の規則、#493）。

### 3. pure_mcts_uct（#473。個別 Issue なし）

- 目的: UCT の基準個体を置く（学習なし、random rollout のみ）。
- 着手: 選択は Q + c√(ln N / n)。未訪問の手を優先する。展開後は random rollout で終局または上限手数まで進める。根では訪問数が最大の手を選ぶ。
- 学習: なし。
- 予算: `node_limit` を rollout 数とする。rollout の上限手数と c は提案値（c=√2、上限手数は #493 で確定）。
- 比較: `pure_flat_monte_carlo` 相当の探索（#475）と、探索数を揃えて比べる。
- 未決: c と rollout 上限（#493）。

### 4. pure_mcts_puct（#473。個別 Issue なし）

- 目的: 固定の PV model の prior を使う MCTS の基準個体を置く。
- 着手: 選択は Q + c_puct · P · √N / (1 + n)。P は固定 PV model の policy で、合法手の中で再正規化する。根では訪問数が最大の手を選ぶ。
- 学習: 本候補は学習しません。PV model は外部で学習した固定 checkpoint を使い、対局中に更新しません。
- 予算: `node_limit`。c_puct の提案値は 1.5（確定は #493）。
- 必須: `model_id` と checkpoint の version を Registry に入れる（#493）。
- 比較: `pure_mcts_uct`（prior を使わない版）と、同じ予算で比べる。
- 未決: c_puct、checkpoint の指定方法（#493）。

### 5. pure_proof_number_search（#473。個別 Issue なし）

- 目的: 勝敗命題の証明を探す基準個体を置く。
- 着手: 手番がある局面を OR ノード、相手番を AND ノードとして、証明数と反証数を更新する。OR は min と sum、AND は sum と min で更新する。未確定なら `pure_evaluation` の値を fallback にする。
- 学習: なし。
- 合法性: 証明の経路は `generate_legal_moves` の手だけを使う。千日手は `adjudicate_repetition` の引き分けとして扱う（扱いの規則は #493）。
- 予算: `node_limit`。証明が出るまたは予算が尽きた時点で止める。
- 検査: 証明された手順を checker で再生して検査する。
- 未決: 千日手と持将棋の証明への扱い、fallback の評価器（#493）。

### 6. pure_evaluation（#473。#206 と照合）

- 目的: 手作りの静的評価だけで選ぶ基準個体を置く。
- 着手: 固定の特徴重みで各後継局面を評価し、全合法後継の負評価の最大を選ぶ（1 手先読み）。
- 学習: なし。特徴重みは固定します。
- 予算: 1 手あたり合法手数分の評価。
- 照合: #206 の評価関数型 AI の評価器と同一かを判定する（#493）。同一なら統合し、違うなら特徴の差を書く。
- 未決: 特徴集合と重み（#493）。

### 7. pure_policy（#473。個別 Issue なし）

- 目的: 学習済みの policy の argmax だけで選ぶ個体を置く。
- 着手: 合法手以外の logit をマスクし、残りの logit が最大の手を選ぶ。同点は seed で決める。
- 学習: 教師着手の分類（CE）で学習する。対局単位で train と heldout に分ける。
- 予算: 1 手あたり 1 回の推論。
- 比較: `pure_supervised_policy` と重なるため、統合の判定を #493 で行う。判定まで両方を残す。
- 未決: 統合判定（#493）。

### 8. pure_value（#473。個別 Issue なし）

- 目的: 対局結果の回帰で学習した value だけで選ぶ個体を置く。
- 着手: 全合法後継の value の負値の最大を選ぶ（1 手先読み）。
- 学習: 対局結果を回帰する（損失は MSE または logistic。#493 で決める）。対局単位で split し、自己対局データと棋譜データを区別して記録する。
- 比較: `pure_evaluation`（手作りの value）と比べる。
- 未決: 損失関数と学習データの割合（#493）。

### 9. pure_policy_value（#473。個別 Issue なし）

- 目的: 固定の policy と value を組み合わせ、探索なしで選ぶ個体を置く。
- 着手: policy の上位 K 手を候補にし、その中で value が最大の手を選ぶ。K の提案値は 5（確定は #493）。
- 学習: 固定 PV model を外部で学習した checkpoint。対局中は更新しません。
- 予算: 1 手あたり 1 回の推論。
- 比較: `pure_policy`、`pure_value` と、探索なしの範囲で比べる。
- 未決: K、model_id（#493）。

### 10. pure_tree（#473。#12 の純粋木構造と照合）

- 目的: 履歴の key を付けた node と edge の統計を持つ木の個体を置く。
- 着手: 現在の局面の node から、子の統計（訪問数、勝敗の合計）が最大の手を選ぶ。統計がない時は fallback（`pure_evaluation`）を使う。
- 学習: 自己対局の結果で統計を更新する。学習と対局を分ける。
- 保存: [Pure Tree v1 永続形式](../ai/tree/PURE_TREE_V1.md) を使う。保存は atomic に行う。
- 未決: fallback の評価器と統計の上限（#493）。#12 との統合判定も #493 で行う。

### 11. pure_random_avoid（#207 RandomAvoid と照合）

- 目的: 悪手の閾値内から一様に選ぶ個体を置く。
- 着手: 各合法手の badness を求め、閾値 t 以内の手から一様に選ぶ。閾値内の手がなければ、badness が最小の手を選ぶ。
- 学習: なし。badness は [悪手ラベル生成](../training/BAD_MOVE_LABEL_GENERATOR_V1.md) の評価器を使う。
- 予算: 合法手数分の評価。
- 照合: #207 と同一の個体かを判定する（#493）。同一なら統合する。
- 未決: 閾値 t の既定値（#493）。

### 12. pure_td_lambda（#473。個別 Issue なし）

- 目的: 自己対局の TD 誤差で value を学習する個体を置く。
- 着手: 1 手先読みで後継の V を比べ、手番の符号を揃えて最大の手を選ぶ。
- 学習: V(s) を TD(λ) で更新する。eligibility trace を使い、終局で trace を reset する。学習中の重みは対局中に更新しません（推論は固定 checkpoint）。
- 予算: 学習率 α、λ、割引率 γ は提案値（α=0.01、λ=0.8、γ=1.0。確定は #493）。
- 比較: `pure_value`（対局結果の回帰）と比べる。

### 13. pure_q_learning（#473。個別 Issue なし）

- 目的: off-policy の Q 学習の基準個体を置く。
- 着手: 推論時は合法手の中で Q が最大の手を選ぶ。
- 学習: Q(s,a) ← Q(s,a) + α(r + γ · max Q(s',·) を負に反転した target − Q(s,a))。相手の手番の符号を反転して扱い、合法手のマスクをかける。学習時の探索行動は ε-greedy で集める（ε は #493）。
- 終局: 終局後の target は 0 とする。
- 未決: Q の表現（表形式か関数近似か、#493）、α・γ・ε（#493）。

### 14. pure_sarsa（#473。個別 Issue なし）

- 目的: on-policy の Q 学習の基準個体を置く。
- 着手: 推論時は合法手の中で Q が最大の手を選ぶ。
- 学習: 実際に選んだ次の手の Q(s',a') を target にする。episode の中では方策を固定する。
- 比較: `pure_q_learning` と、target の違いだけを比べる。
- 未決: 方策の固定の単位（episode の定義、#493）。

### 15. pure_dqn（#473。個別 Issue なし）

- 目的: 深層 Q 学習の基準個体を置く。
- 着手: 合法手の index に対応する Q head の値を、合法手のマスクの下で比べ、最大の手を選ぶ。
- 学習: replay buffer と target network を持つ。terminal の target は 0 にする。自己対局データと棋譜データを区別する。checkpoint は対局中に固定する。
- 予算: target network の更新間隔、replay の容量（#493 で決める）。
- 未決: 手の符号化（move index の定義、#493）。

### 16. pure_reinforce（#473。個別 Issue なし）

- 目的: Monte Carlo の policy gradient の基準個体を置く。
- 着手: 合法手のマスクをかけた softmax から選ぶ（推論時は確率的に選ぶか、argmax にするかを preset で決める）。
- 学習: 対局の return G_t と log π(a|s) の勾配を使う。baseline は preset（なし、または移動平均）で決める。
- 予算: 学習率と batch の大きさ（#493）。
- 未決: baseline の既定、推論時の選択方法（#493）。

### 17. pure_actor_critic（#473。個別 Issue なし）

- 目的: advantage を使う標準の actor-critic の基準個体を置く。
- 着手: 合法手のマスクをかけた policy から選ぶ。
- 学習: policy の損失は advantage A の重み付き log 尤度、critic は TD target で学習する。entropy の係数は設定で決める。
- 比較: `pure_reinforce`（baseline の違い）と比べる。
- 未決: 係数と advantage の計算（1 段か n 段か、#493）。

### 18. pure_ppo（#473。個別 Issue なし）

- 目的: clip を使う policy 最適化の基準個体を置く。
- 着手: 合法手のマスクをかけた policy から選ぶ。
- 学習: 古い policy との比率を clip（clip 幅の提案値は 0.2、確定は #493）。GAE を使い、固定した rollout の batch で複数回学習する。
- 比較: `pure_actor_critic`（clip の有無）と比べる。
- 未決: GAE の λ、epoch 数（#493）。

### 19. pure_supervised_policy（#473。個別 Issue なし）

- 目的: 棋譜の着手を教師にした分類の基準個体を置く。
- 着手: 合法手のマスクをかけた logit の argmax を選ぶ。
- 学習: 教師着手で CE を最小化する。対局単位で split し、合法手のマスクを損失と推論の両方にかける。自己対局データは使わない。
- 評価: top-1 と top-k の精度を heldout で測る。
- 未決: top-k の k（#493）、統合の判定（`pure_policy` との関係、#493）。

### 20. pure_cfr（#473。個別 Issue なし）

- 目的: 反実仮想 regret 最小化の基準個体を置き、将棋での実用範囲を検証する。
- 着手: regret matching で戦略を更新し、平均戦略から選ぶ。
- 学習: 反復の回数で学習する。小木の regret matching を参照する。
- 前提: 将棋は完全情報ゲームのため、CFR は抽象化した木でだけ使う。抽象化（手の集約、局面の打ち切り）の定義は #493 で決める。
- 未決: 抽象化の定義、反復回数（#493）。

### 21. pure_muzero（#473。#221 と照合）

- 目的: 潜在状態で遷移と探索を行う MuZero 系の基準個体を置く。
- 着手: representation（局面 → 潜在）、dynamics（潜在と手 → 報酬と次の潜在）、prediction（潜在 → policy と value）を使い、潜在上で MCTS を行う。
- 学習: reward、value、policy の unroll 損失で学習する。unroll の長さ K は提案値 5（確定は #493）。自己対局データを使う。
- 合法性: 根の手は Core の合法手だけを候補にする。潜在上の展開は Core で検査しないため、展開の中の手は policy の合法マスクで制限する。
- 照合: #221 の Learned World Model 系との統合の判定を #493 で行う。
- 未決: K、潜在の次元（#493）。

### 22. pure_alphazero（#473。個別 Issue なし）

- 目的: 自己対局の MCTS と PV 学習の基準個体を置く。
- 着手: PUCT の MCTS で探索し、訪問数が最大の手を選ぶ。
- 学習: MCTS の訪問分布を policy の教師、対局の終局結果を value の教師にする。自己対局データを使い、棋譜データと区別する。
- 比較: `pure_mcts_puct`（固定 model）と `pure_muzero`（潜在遷移）と比べる。
- 未決: 探索数と学習の世代の定義（#493）。

### 23. pure_expert_iteration（#473。個別 Issue なし）

- 目的: 探索の教師から方策を反復学習する基準個体を置く。
- 着手: 世代ごとに、固定した expert（探索器）で着手する。
- 学習: expert の探索結果を教師にして student を学習する。student を次の世代の expert にする。世代ごとに checkpoint を固定して保存する。
- 比較: `pure_alpha_beta`（expert）と `pure_supervised_policy`（student の初期化）と比べる。
- 未決: 世代数、expert の探索予算（#493）。

### 24. pure_nnue（#473。#244 と照合）

- 目的: 差分更新の評価と整数推論を使う軽量評価の基準個体を置く。
- 着手: 探索は `pure_alpha_beta` を使い、葉の評価に NNUE を使う。
- 学習: 探索結果を教師にして評価値を回帰する。
- 検査: 差分の accumulator の値が、全再計算の値と一致することを、無作為の局面で試験する。
- 照合: #244 の NNUE 研究枠との統合の判定を #493 で行う。
- 未決: 特徴集合、量子化の桁数（#493）。

### 25. pure_continual_learning（#473。#557 と照合）

- 目的: 新しい世代の学習で古い戦略を忘れないかを測る個体を置く。
- 着手: 1 手先読みで、現在の model の value が最大の手を選ぶ。
- 学習: 時系列の batch と replay を使う。旧世代の heldout で忘却を測る。推論は固定 checkpoint を使う。
- 照合: #557（発展型）との統合の判定を #493 で行う。
- 未決: replay の割合、世代の定義（#493）。

### 26. pure_decision_transformer（#473。個別 Issue なし）

- 目的: 目標 return を条件にした系列モデルの基準個体を置く。
- 着手: return-to-go、状態、行動の順の因果 token を入力し、合法手のマスクをかけた行動の logit から選ぶ。
- 学習: オフラインの対局データ（結果つきの棋譜）で学習する。対局単位で split する。
- 推論: 目標 return は固定する（勝ちの 1 を提案値とし、確定は #493）。
- 比較: `pure_supervised_policy`（return の条件がない版）と比べる。

### 27. pure_trajectory_transformer（#473。個別 Issue なし）

- 目的: 未来の軌跡を生成して根の手を選ぶ個体を置く。
- 着手: 未来の token を自己回帰で生成する。生成された手は Core で再生して合法性を確かめ、違反は捨てる。根の手は、生成された軌跡の return の最大で選ぶ。
- 学習: オフラインの対局データで学習する。
- 予算: 生成する軌跡の数と長さ（#493）。
- 比較: `pure_decision_transformer`（生成を伴わない版）と比べる。

### 28. pure_episodic_memory（#473。#268 と照合）

- 目的: 似た過去局面の結果を記憶から引く個体を置く。
- 着手: 局面の embedding の近傍 k 件を引き、結果の重み付き平均が最大の手を選ぶ。未知の局面（近傍が閾値を超える）は fallback（`pure_evaluation`）にする。
- 学習: 記憶への書き込みは train split だけから行う。heldout の局面を書き込まない。
- 照合: #268 の外部 Memory 検索との統合の判定を #493 で行う。
- 未決: k、閾値、embedding の定義（#493）。

### 29. pure_information_gain_search（#473。#555 と照合）

- 目的: 予測の不確実性の減少を探索の優先度にする個体を置く。
- 着手: 各枝の予測の不確実性（ensemble の分散、または訪問数に基づく量）を求め、value と不確実性の減少の和で枝を選ぶ。根は基準の value を使う。
- 学習: ensemble の各メンバーを train split で学習する。
- 照合: #555（発展型）との統合の判定を #493 で行う。
- 未決: 不確実性の定義、重み（#493）。

### 30. pure_meta_learning（#473。#558 と照合）

- 目的: 相手や局面の課題に少数の対局で適応する個体を置く。
- 着手: 課題（相手または局面の型）ごとに support と query に分ける。内側の更新で適応し、適応した model で手を選ぶ。
- 学習: 外側で、適応後の query の損失を使って更新する。評価時は query の情報を適応に使わない（漏洩禁止）。
- 照合: #558（発展型）との統合の判定を #493 で行う。
- 未決: 内側の step 数と学習率（#493）。

### 31. pure_novelty_search（#473。個別 Issue なし）

- 目的: 勝敗と別に、新しい戦い方を探す個体を置く。
- 着手: 行動の記述子（指した手の種類の分布など）を作り、archive の k 近傍までの平均距離を新規性とする。新規性が最大の合法手を選ぶ。
- 学習: なし。archive は対局の結果に関係なく、新しい記述子を追加する。
- 記録: 勝敗は新規性と別に集計する。
- 未決: 記述子の定義、k、追加の閾値（#493）。

### 32. pure_quality_diversity（#473。#556 と照合）

- 目的: 記述子の bin ごとに最良の個体を保存し、多様性を保つ個体を置く。
- 着手: 現在の局面の記述子の bin に保存された elite（評価の最大の手）を選ぶ。bin が空なら `pure_evaluation` の手を使う。
- 学習: 保存する elite は、対局の中で `pure_evaluation` の評価により更新する。
- 照合: #556（発展型）との統合の判定を #493 で行う。
- 未決: bin の分け方、固定の選択方針（#493）。

### 33. pure_successor_features_gpi（#473。個別 Issue なし）

- 目的: 再利用できる価値の分解（successor features と GPI）の基準個体を置く。
- 着手: ψ(s,a) と報酬の重み w の内積で Q_i を求め、π(s) = argmax_a max_i Q_i(s,a) で手を選ぶ（合法手のマスクをかける）。
- 学習: ψ は TD で学習し、w は報酬の回帰で求める。
- 比較: `pure_value`（単一の value）と比べる。
- 未決: w の集合（複数の policy の数、#493）。

### 34. pure_uniform_random（#473。個別 Issue なし）

- 目的: 合法手から一様に選ぶ、最も単純な基準個体を置く。
- 着手: 合法手から一様に選ぶ。
- 学習: なし。
- 試験: seed を固定し、頻度を χ² 検定で確かめる。
- 比較: `pure_epsilon_greedy`（ε=1 と同じ）と比べる。

### 35. pure_softmax_move_sampling（#473。個別 Issue なし）

- 目的: 評価値の softmax で確率的に選ぶ個体を置く。
- 着手: 1 手先読みの評価 s に対し、p ∝ exp((s − max s) / T) で選ぶ。数値は max を引いて安定にする。
- 学習: なし。
- 試験: T → 0 で argmax と一致し、T → ∞ で一様に近づくことを確かめる。T は正にする。
- 未決: T の既定値（#493）。

### 36. pure_epsilon_greedy（#473。個別 Issue なし）

- 目的: 確率 ε で探索的に選ぶ個体を置く。
- 着手: 確率 ε で合法手から一様に選び、それ以外は 1 手先読みの評価が最大の手を選ぶ。
- 学習: なし。
- 試験: ε=0 で argmax と一致し、ε=1 で一様と一致することを確かめる。
- 未決: ε の既定値（#493）。

### 37. pure_genetic_programming_evaluator（#473。個別 Issue なし）

- 目的: 進化で評価式を作る個体を置く。
- 着手: 1 手先読みで、進化で得た評価式が最大の手を選ぶ。
- 学習: 型付きの AST を使い、演算（加減乗と保護された除算。0 で割るときは 1 を返す）を持つ。葉は `pure_evaluation` の特徴。変異と交叉で進化させる。
- fitness: 同じ予算で、固定の局面集合の対局の勝率で比べる。学習と評価の局面集合は分ける。
- 固定: 進化の終了後、Champion の式を固定する。
- 未決: 個体数、世代数（#493）。

### 38. pure_median_rank_random（#473。第7次の機械的手法）

- 目的: 評価順位の中央の帯から一様に選ぶ個体を置く。
- 着手: 1 手先読みの評価で合法手を順位づけ、中央の順位を中心とする K 手から一様に選ぶ。K の提案値は 5（確定は #493）。
- 規約: 偶数の場合は中央の 2 つの順位の下側を中心にする。同点は手の符号化の順で並べる。
- 学習: なし。
- 未決: K、中央の規約（#493）。

### 39. pure_median_score_random（#473。#354 と照合）

- 目的: 評価値の中央値に近い K 手から一様に選ぶ個体を置く。
- 着手: 評価値の中央値を求め、距離の近い K 手から一様に選ぶ。尺度（センチポーン）は固定する。
- 照合: #354（Median-Band Random AI）と同一かを判定する（#493）。#354 は強い探索器の評価を使うため、評価器の違いを書く。
- 未決: K、評価器（#493）。

### 40. pure_topk_random（#473。個別 Issue なし）

- 目的: 評価の上位 K 手から一様に選ぶ個体を置く。
- 着手: 1 手先読みの評価の上位 K 手から一様に選ぶ。
- 学習: なし。
- 試験: K=1 で argmax、K=全手で一様と一致することを確かめる。
- 未決: K の既定値（#493）。

### 41. pure_rank_sampling（#473。個別 Issue なし）

- 目的: 順位に反比例する確率で選ぶ個体を置く。
- 着手: 順位 r（1 始まり）の重みを 1/r とし、正規化して選ぶ。同順位には同じ重みを与える（同順位の場合は最小の順位 r を使う）。
- 学習: なし。
- 未決: 同順位の規約の最終判断（#493）。

### 42. pure_uncertainty_random（#473。個別 Issue なし）

- 目的: 不確実性に比例する確率で選ぶ個体を置く。
- 着手: 各合法手の非負の不確実性（ensemble の評価の分散など）を重みにして選ぶ。全部が 0 のときは一様に選ぶ。負の値は 0 に切り詰める。
- 学習: ensemble の各メンバーは固定 checkpoint を使う。
- 未決: ensemble のメンバー数と分散の定義（#493）。

### 43. pure_random_branch_point（#473。個別 Issue なし）

- 目的: 探索の途中の分岐点で乱数を入れる個体を置く。根の選択とは区別する。
- 着手: `pure_alpha_beta` の探索中、指定した ply（または評価差が閾値 δ 以内の分岐）で、子を seed 付きで一様に選び、以降の探索を続ける。根は通常の探索で選ぶ。
- 学習: なし。
- 未決: 指定 ply と δ（#493）。

## 未完了（#473・#493）

- 照合候補（#207、#206、#354、#221、#244、#268、#555〜#558、#12）が同一の手法かを判定します（#493）。
- 統合の判定（`pure_policy` と `pure_supervised_policy` など、重なる候補）は #493 で行います。判定まで両方を残します。
- 各 preset の既定値（K、c、ε、T、λ、α、γ、clip 幅、unroll 長など）は、提案値です。確定は #493 で行います。
- Registry の `kind`、`layer`、`orchestrator_config_hash`、非学習型の `model_id` の扱いは #493 で決めます。
- 中断要求の API は #498 の決定を待ちます。
- 名前なし353件の台帳の重複排除（[#473 の第0段階](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473)）は、本文の範囲外で未完了です。

## 検証

- `python3 -I tools/check_docs.py doc` で、目次・見出し・到達性を確かめます。
- `python3 tools/check_links.py doc/development/PURE_43_INDIVIDUAL_DESIGN.md` で、リンク切れがないことを確かめます。
