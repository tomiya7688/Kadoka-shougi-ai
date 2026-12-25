# 名前なし43候補の実装着手仕様と共通契約

- 目的: 名前なしPure AIの第6次・第7次の43候補について、実装の前に確認する共通契約と、候補ごとの着手仕様と対象 Issue を定めます。
- 状態: 実装中（13件を実装。Registry 登録と学習型は未実装。欠落リストの承認は主担当が行います）
- 最終確認日: 2026-12-25
- 関連: [名前なし手法単体AIの構築キュー](PURE_TECHNIQUE_AI_QUEUE.md)、[名前なしReference AIの個別設計（#474〜#489）](PURE_REFERENCE_AI_DESIGN.md)、[AI構築キュー](AI_BUILD_QUEUE.md)、[競技個体Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md)、[探索要求 Search Request v1](../specifications/SEARCH_REQUEST_V1.md)

> **この文書は日本語正本（canonical document）です。** 候補の対象範囲と共通契約は、この文書を正として扱います。

## 要約

Issue #493 は、[#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473) の第6次・第7次の43候補（維持13件、追加照合24件、復活6件）の着手仕様と共通契約を定めます。第8次・第9次の16件（#474〜#489）は [名前なしReference AIの個別設計](PURE_REFERENCE_AI_DESIGN.md) に従うため、この文書の対象外です。

共通契約は、既存の `kadoka::shogi::Engine`（履歴つき要求は `SearchRequest`）と `ParticipantRegistry` に合わせます。候補ごとの仕様は、Issue #473 本文の着手仕様を要約したものです。43件には候補専用の Issue がありません。そのため対象 Issue は #473 とし、既存の Issue（#207 など）と照合する候補だけ、その番号を書きます。個別 Issue を作るか、既存設計へ統合するかは、#493 で判断します。

この文書は、実装の担当が欠落リストを作るための入口です。承認された行だけを実装し、コストを理由に省きません（[AI構築キュー](AI_BUILD_QUEUE.md) の規則に従います）。

## 対象

| 区分       | 件数  | 候補                                                                                                                                                                                                                                                             |
| -------- | --- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 第6次 維持   | 13  | continual_learning、decision_transformer、trajectory_transformer、episodic_memory、information_gain_search、meta_learning、novelty_search、quality_diversity、successor_features_gpi、uniform_random、softmax_move_sampling、epsilon_greedy、genetic_programming_evaluator |
| 第6次 追加照合 | 24  | minimax から nnue まで（候補一覧の 1〜24 行）                                                                                                                                                                                                                               |
| 第7次 復活   | 6   | median_rank_random、median_score_random、topk_random、rank_sampling、uncertainty_random、random_branch_point                                                                                                                                                        |

識別子は `pure_<手法>` とし、名前は「Tomiya pure \<手法名> AI」とします。キャラクター名は付けません。

## 共通契約

### Engine の契約

- 各候補は `kadoka::shogi::Engine` を継承します。`name()` は識別子 `pure_<手法>` を返します。
- `search(const Position&, const SearchLimits&)` は必ず override します。`SearchLimits` の `time_limit`、`node_limit`、`depth_limit` の制限を守ります。
- 履歴が必要な候補（千日手や連続王手を探索内で判定する候補）は、`search(const SearchRequest&)` も override し、`history_aware()` を `true` にします。履歴の末尾と探索対象の局面の一致は、既定の検証（[探索要求 Search Request v1](../specifications/SEARCH_REQUEST_V1.md)）に従います。
- 戻り値は既存の `SearchResult`（`best_move`、`score_cp`、`nodes`、`depth`、`info`、`action`）だけを使います。`action` は `Move` にします。`seed`、`cancel`、`version` などの新しいフィールドを `SearchResult` に追加しません（[#498](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/498) の方針に従います）。
- 合法手の生成、終局判定、千日手判定は Core の関数だけを使います。独自の合法手生成や千日手判定を作りません。合法手違反はゼロにします。
- 中断要求の API は、この契約では定めません（#498 で扱います）。

### ParticipantRegistry の契約

Registry の個体 ID は [競技個体Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md) の規則で作ります。

| フィールド                      | 本仕様の扱い                                                                   | 未決定の扱い |
| -------------------------- | ------------------------------------------------------------------------ | ------ |
| `family`                   | `pure_<手法>` と同じ ASCII token にします。                                        | なし     |
| `kind`                     | 種別の値（`classical`、`experimental` など）を、主担当が登録前に決めます。                       | #493   |
| `layer`                    | `raw`、`integrated`、`full` のどれにするかを、主担当が登録前に決めます。                         | #493   |
| `model_id`、`model_version` | 学習型は固定 checkpoint の ID と version を入れます。非学習型は Registry が空を拒否するため、扱いを決めます。 | #493   |
| `search_config_hash`       | 探索の preset（深さ、展開数、seed など）を正規化して hash にします。                              | なし     |
| `orchestrator_config_hash` | 単独の AI のため、orchestrator の設定を定義するかを決めます。                                  | #493   |
| `time_control_config_hash` | 時間制御の設定を正規化して hash にします。                                                 | なし     |

### 学習と評価の契約

- 学習型は、対局単位で train と heldout を分割します。同じ対局の手を両方に入れません。
- 学習型は、推論時に固定 checkpoint を使います。対局中に重みを更新しません。
- 自己対局から作ったデータと外部棋譜由来のデータを区別して記録します。
- 探索だけの候補（学習が不要な候補）は、この節を適用しません。

### 実装の順序

1. 単体 fixture（小木の正解など、手法の既知の結果）でテストします。
1. Engine の adapter を作ります。
1. ParticipantRegistry に登録し、ID が `pure_<手法>` と一致することを確かめます。
1. 先後ペアで、同じ予算の対局を行います。

### 比較と完了条件

- 比較は、同一の特徴、同一のデータ、同一の時間予算で、標準評価器と同系統の baseline を使います。
- 記録する指標は、勝率、悪手率、p95 着手時間、メモリ、手法固有の探索数または予測誤差です。
- 完了条件は、固定 seed で再現すること、合法手違反がゼロであること、Registry ID が識別子と一致すること、リーグに登録されていること、単体テストと `python3 tools/check_docs.py doc`、`python3 tools/check_links.py` が通ることです。

### 統合の規則

- 既存の設計と同等の候補は統合します（[#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473) の規則）。
- Negamax は Minimax の等価実装として統合します。PVS と NegaScout は Alpha-Beta の preset として統合します（[名前なし手法単体AIの構築キュー](PURE_TECHNIQUE_AI_QUEUE.md) の判断）。
- 名前付きの発展型 AI と役割が重なる候補は、統合の判定を #493 で行います。判定が出るまで、両方を残します。

### 欠落リストと承認

- 担当は、実装の前に、候補ごとの欠落リストを作ります。各行は Issue 番号か本文の節を指します。
- 主担当が承認するまで実装しません。Issue 本文が更新された時は、[AI構築キュー](AI_BUILD_QUEUE.md) の「作成中の Issue 更新」に従います。

## 候補ごとの着手仕様

「対象 Issue」は、その候補の個別 Issue があればその番号を書きます。ない場合は #473 を対象とし、個別 Issue の作成要否は #493 で判断します。

| 順   | 識別子                                  | 対象 Issue          | 照合・既存設計                                                                       | 着手仕様（Issue 本文の要約）                                                                             |
| --- | ------------------------------------ | ----------------- | ----------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------- |
| 1   | `pure_minimax`                       | #473（個別なし。#493）   | Negamax を統合                                                                   | 固定深さで全合法手を列挙し、手番を反転した negamax と葉評価で選ぶ。小木の正解 fixture で確かめる。                                    |
| 2   | `pure_alpha_beta`                    | #473（個別なし。#493）   | [αβ探索 v1](../ai/tree/ALPHA_BETA_SEARCH_V1.md)、PVS と NegaScout は preset        | 同じ葉評価と深さで αβ 枝刈りをする。minimax と結果が一致することと、node 数を比較する。                                          |
| 3   | `pure_mcts_uct`                      | #473（個別なし。#493）   | なし                                                                            | 評価は Q+c√(ln N/n)。未訪問の手を優先し、random rollout を使う。根では訪問数が最大の手を選ぶ。                                 |
| 4   | `pure_mcts_puct`                     | #473（個別なし。#493）   | 固定 PV model を使うため、model_id が必要                                                | 評価は Q+cP√N/(1+n)。固定の PV model を使い、合法手の prior を再正規化する。根では訪問数が最大の手を選ぶ。                          |
| 5   | `pure_proof_number_search`           | #473（個別なし。#493）   | なし                                                                            | OR ノードは min と sum、AND ノードは sum と min で証明数を更新する。証明が未確定なら通常の評価を fallback にする。証明を checker で検査する。 |
| 6   | `pure_evaluation`                    | #473（個別なし。#493）   | なし                                                                            | 固定の特徴重みで評価し、全合法後継の負評価の最大を選ぶ。                                                                  |
| 7   | `pure_policy`                        | #473（個別なし。#493）   | 教師分類と同じ学習                                                                     | 合法手のマスクをかけた後の logit の argmax を選ぶ。同点は seed で決める。教師データで分類して学習する。                                |
| 8   | `pure_value`                         | #473（個別なし。#493）   | 対局結果の回帰                                                                       | 後継局面の value の負値の最大を選ぶ。対局結果を回帰して学習する。                                                          |
| 9   | `pure_policy_value`                  | #473（個別なし。#493）   | 固定 PV model                                                                   | 固定の PV model で、policy により候補の順を決め、value で選ぶ。探索は使わない。                                           |
| 10  | `pure_tree`                          | #473（個別なし。#493）   | [Pure Tree v1 永続形式](../ai/tree/PURE_TREE_V1.md)                               | 履歴の key を付けた node と edge の統計を持つ。保存は atomic にする。空の木のときは fallback を使う。                          |
| 11  | `pure_random_avoid`                  | #207（RandomAvoid） | #207 と同一かを #493 で判定。[悪手ラベル生成](../training/BAD_MOVE_LABEL_GENERATOR_V1.md) も参照 | 悪手の閾値内の手から一様に選ぶ。閾値内の手がなければ、最小の badness の手を選ぶ。                                                 |
| 12  | `pure_td_lambda`                     | #473（個別なし。#493）   | なし                                                                            | V(s) を更新するとき eligibility trace を使う。手番の符号を揃え、終局で reset する。                                     |
| 13  | `pure_q_learning`                    | #473（個別なし。#493）   | なし                                                                            | Q(s,a) を、報酬と相手の手番の負の max Q で更新する。合法手のマスクをかける。                                                 |
| 14  | `pure_sarsa`                         | #473（個別なし。#493）   | なし                                                                            | 実際に選んだ次の手の Q を target にする。episode の中では方策を固定する。                                                |
| 15  | `pure_dqn`                           | #473（個別なし。#493）   | なし                                                                            | 合法手のマスク付きの Q head を使う。replay と target network を持ち、terminal をマスクする。                            |
| 16  | `pure_reinforce`                     | #473（個別なし。#493）   | なし                                                                            | 対局の return と log policy の勾配を使う。合法手のマスクをかけ、baseline は preset ごとに決める。                           |
| 17  | `pure_actor_critic`                  | #473（個別なし。#493）   | なし                                                                            | policy の損失は advantage、critic は TD target で学習する。entropy は設定で決める。                               |
| 18  | `pure_ppo`                           | #473（個別なし。#493）   | なし                                                                            | 古い policy との比率を clip する。GAE を使い、合法手のマスクをかける。固定した rollout の batch で学習する。                       |
| 19  | `pure_supervised_policy`             | #473（個別なし。#493）   | 教師着手                                                                          | 教師の着手で CE を最小化する。対局単位で split し、合法手のマスクをかける。top-k 精度を測る。                                       |
| 20  | `pure_cfr`                           | #473（個別なし。#493）   | 小木の regret matching を参照                                                       | regret matching と平均戦略を使う。将棋の抽象化を明示する。                                                         |
| 21  | `pure_muzero`                        | #473（個別なし。#493）   | なし                                                                            | representation、dynamics、prediction を持つ。latent MCTS を使い、reward、value、policy の unroll 損失で学習する。  |
| 22  | `pure_alphazero`                     | #473（個別なし。#493）   | なし                                                                            | 自己対局の MCTS の訪問分布と終局結果を、PV の教師にする。                                                             |
| 23  | `pure_expert_iteration`              | #473（個別なし。#493）   | なし                                                                            | 固定した expert で探索して教師を作る。student を学習し、次の世代の expert にする。                                         |
| 24  | `pure_nnue`                          | #473（個別なし。#493）   | なし                                                                            | 差分の accumulator と整数推論を使う。全再計算と結果が一致することを確かめる。                                                 |
| 25  | `pure_continual_learning`            | #473（#557 と照合）    | #557（発展型、統合判定は #493）                                                          | 時系列の batch と replay を使う。旧 heldout の忘却を測る。checkpoint は固定する。                                    |
| 26  | `pure_decision_transformer`          | #473（個別なし。#493）   | なし                                                                            | return-to-go、state、action を因果 token にする。推論時の目標 return は固定する。合法手のマスクをかける。                      |
| 27  | `pure_trajectory_transformer`        | #473（個別なし。#493）   | なし                                                                            | 未来の token を自己回帰で生成する。Core で再生して合法性を確かめ、根の手を選ぶ。                                                |
| 28  | `pure_episodic_memory`               | #473（個別なし。#493）   | なし                                                                            | 履歴の key と embedding の近傍を使う。結果を集計し、未知の局面は fallback にする。                                        |
| 29  | `pure_information_gain_search`       | #473（#555 と照合）    | #555（発展型、統合判定は #493）                                                          | 候補の枝の予測の不確実性の減少を、探索の優先度にする。根は基準の value を使う。                                                   |
| 30  | `pure_meta_learning`                 | #473（#558 と照合）    | #558（発展型、統合判定は #493）                                                          | 相手や局面の課題ごとに support と query に分ける。内側で適応し、外側で更新する。評価時に漏洩させない。                                   |
| 31  | `pure_novelty_search`                | #473（個別なし。#493）   | なし                                                                            | 行動の記述子と archive の距離を fitness にする。対局の勝敗とは別に集計する。                                               |
| 32  | `pure_quality_diversity`             | #473（#556 と照合）    | #556（発展型、統合判定は #493）                                                          | 記述子の bin ごとに elite を保存する。探索と品質を分けて、固定の選択方針を使う。                                                |
| 33  | `pure_successor_features_gpi`        | #473（個別なし。#493）   | なし                                                                            | ψ(s,a) と報酬の重み w の内積を使う。複数の policy の max で合法手を選ぶ。                                              |
| 34  | `pure_uniform_random`                | #473（個別なし。#493）   | なし                                                                            | 合法手から一様に選ぶ。seed は固定する。頻度を χ² 検定で確かめる。                                                         |
| 35  | `pure_softmax_move_sampling`         | #473（個別なし。#493）   | なし                                                                            | score を T で割った安定な softmax で選ぶ。T は正にする。極限の比較を行う。                                               |
| 36  | `pure_epsilon_greedy`                | #473（個別なし。#493）   | なし                                                                            | 確率 ε で一様に選ぶ。それ以外は argmax にする。ε=0 と ε=1 で試験する。                                                 |
| 37  | `pure_genetic_programming_evaluator` | #473（個別なし。#493）   | なし                                                                            | 型付きの AST を使い、保護された演算を持つ。変異と交叉で進化させる。fitness は同じ予算で比べ、Champion を固定する。                          |
| 38  | `pure_median_rank_random`            | #473（個別なし。#493）   | 第7次の機械的手法                                                                     | 評価順位の中央値の K 手から一様に選ぶ。偶数の場合と同点の規約を決める。                                                         |
| 39  | `pure_median_score_random`           | #473（#354 と照合）    | #354 Median-Band Random AI（統合判定は #493）                                        | 評価値の中央値から距離の近い K 手から一様に選ぶ。尺度は固定する。                                                            |
| 40  | `pure_topk_random`                   | #473（個別なし。#493）   | なし                                                                            | 評価の上位 K 手から一様に選ぶ。K=1 と全手で試験する。                                                                |
| 41  | `pure_rank_sampling`                 | #473（個別なし。#493）   | なし                                                                            | 順位 r の重み 1/r を正規化して選ぶ。同順位には同じ重みを与える。                                                          |
| 42  | `pure_uncertainty_random`            | #473（個別なし。#493）   | なし                                                                            | ensemble の分散などの非負の不確実性で重み付けする。全部が 0 のときは一様にする。                                                |
| 43  | `pure_random_branch_point`           | #473（個別なし。#493）   | なし                                                                            | 探索中の指定した ply や分岐で、seed 付きで抽出する。根の選択とは区別する。                                                    |

## 実装状況（#493）

Core の合法手生成と終端判定だけを使う候補を `tools/pure_candidates`（CMake: `kadoka_shogi_pure_candidates`、テスト: `kadoka_pure_candidates_test`）に実装しました。各 Engine の `name()` は識別子 `pure_<手法>` を返します。

| 状態                | 識別子                                                                                                                                                                                                                                                                                        | 根拠・理由                                                                                                 |
| ----------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | ----------------------------------------------------------------------------------------------------- |
| 実装（Engine とテスト）   | `pure_minimax`、`pure_alpha_beta`、`pure_evaluation`、`pure_mcts_uct`                                                                                                                                                                                                                         | 固定深さの negamax と αβ（同じ手・評価値を確かめる）。UCT は random rollout。既定の深さ 2、反復 1000、c=1.4 は仮の値（#493）（個別 Issue 未定）  |
| 実装（Engine とテスト）   | `pure_proof_number_search`（展開数の既定 1000、深さの既定 8 は仮の値（#493）。証明できない時は評価の手へ fallback）、`pure_uniform_random`、`pure_epsilon_greedy`、`pure_softmax_move_sampling`、`pure_topk_random`、`pure_rank_sampling`、`pure_median_rank_random`、`pure_median_score_random`                                   | 乱数は SplitMix64 の固定実装（処理系に依らない）。既定の ε=0.1、温度 100 cp、K=3 は仮の値（#493）（個別 Issue 未定）                       |
| 依存（未実装）           | `pure_mcts_puct`、`pure_policy_value`                                                                                                                                                                                                                                                       | 固定の PV model（model_id と固定 checkpoint）が必要。#493 の未決定の model_id 方針の後に実装                                  |
| 依存（未実装）           | `pure_policy`、`pure_value`、`pure_supervised_policy`、`pure_nnue`、`pure_dqn`、`pure_reinforce`、`pure_actor_critic`、`pure_ppo`、`pure_decision_transformer`、`pure_trajectory_transformer`、`pure_muzero`、`pure_alphazero`、`pure_expert_iteration`、`pure_continual_learning`、`pure_meta_learning` | 学習の実行を伴うため、この作業の対象外（学習は実行しない）。学習データ分割と固定 checkpoint の基盤が必要                                            |
| 依存（未実装）           | `pure_uncertainty_random`                                                                                                                                                                                                                                                                  | ensemble の分散を作る定義（モデル群の構成）が #493 で未決定                                                                 |
| 依存（未実装）           | `pure_information_gain_search`、`pure_quality_diversity`、`pure_novelty_search`、`pure_episodic_memory`、`pure_successor_features_gpi`                                                                                                                                                         | 発展型 Issue（#555、#556 など）との統合判定が #493 で未決定。統合後に実装                                                       |
| 実装（Engine とテスト）   | `pure_random_branch_point`                                                                                                                                                                                                                                                                  | 根は最大を選び、指定 ply（既定 1、仮の値（#493））の節点だけ seed 付きで一様に抽出する。抽出 ply が届かない時は minimax と同じ手になることをテストで確かめる。 |
| 未実装（仕様不足）      | `pure_cfr`、`pure_genetic_programming_evaluator`                                                                                                                                                                                                                                             | `pure_cfr` は将棋の抽象化（情報集合の作り方）、`pure_genetic_programming_evaluator` は型付き AST の型と保護演算、fitness の同予算の定義が本文に無い。#493 で定義してから実装する |
| 依存（未実装）           | `pure_td_lambda`、`pure_q_learning`、`pure_sarsa`                                                                                                                                                                                                                                            | 表形式の学習には、状態の key、学習率、報酬、対局単位の train と heldout の分割、固定 checkpoint の基盤が必要。学習基盤（#493 の判断）の後に実装する |
| 既存（本作業の対象外）       | `pure_tree`、`pure_random_avoid`                                                                                                                                                                                                                                                            | `pure_tree` は既存の [Pure Tree v1](../ai/tree/PURE_TREE_V1.md) を使う。`pure_random_avoid` は #207 との同一性判定が必要 |

Registry（`kind`、`layer`、`model_id`、`orchestrator_config_hash`）への登録と、リーグ（`ai_league`）の対局ハーネスは、この段階では未実装です。主担当が #493 の判断を出してから行います。

## 未完了（#493）

- 個別 Issue を持たない候補（表の #473 の行）について、個別 Issue を作るか、既存設計へ統合するかを判断します。
- 照合候補（#207、#354、#555〜#558 の行）が同一の手法かを判定します。
- Registry の `kind`、`layer`、`orchestrator_config_hash`、非学習型の `model_id` の扱いを決めます。
- 候補ごとの欠落リストを作り、主担当が承認します。承認日は [PURE_REFERENCE_AI_DESIGN.md](PURE_REFERENCE_AI_DESIGN.md) と同じ形式で書きます。
- 中断要求の API の扱いは、#498 の決定を待ちます。

## 検証

- `python3 tools/check_docs.py doc` で、目次・見出し・到達性を確かめます。
- `python3 tools/check_links.py doc/development/PURE_43_CANDIDATE_SPEC.md` で、リンク切れがないことを確かめます。
