# Monte-Carlo Graph Search v1（同一局面を共有する探索の比較口）

- 目的: 同一局面への到達を木のノードとして別々に持つ探索（Tree）と、局面ごとに1ノードを共有する探索（Graph）を、同じ予算で比べられる仕様を定めます。
- 状態: v1 仕様（NN の学習は含まず、口と比較の仕様だけを定めます）
- 最終確認日: 2026-12-23

## 要約

この仕様は、PUCT の選択と逆伝播を行う探索を、局面の共有方式（Tree または Graph）で切り替えられるように定めます。Graph は、盤面・手番・持ち駒が同じ局面を1ノードにまとめ、そのノードの NN 評価を1回だけ行います。Tree は経路ごとにノードを作り、同じ局面でも評価を繰り返します。

v1 の目的は、Graph が評価回数・ノード数・探索効率をどれだけ改善するかを、Tree との A/B 比較で測ることです。改善しない場合は、棄却の証拠（`RejectedEvidence`）を残します。有力な論文の手法でも無条件には採用しません。

NN は `PolicyValueEvaluator` という口だけを定めます。v1 の既定の評価器は駒の価値から作る代用品で、NN の強さは示しません。

## 対象読者と使い方

探索の共有方式を比べたい開発者向けの仕様です。`run_graph_search` に予算・設定・評価器を渡して 1 回の探索を行い、`compare_sharing` に局面の列を渡して Tree と Graph の A/B 判定を得ます。

- 参照元の実装: `tools/graph_search/include/kadoka/graph_search/graph_search.hpp` と `tools/graph_search/src/graph_search.cpp`
- 検査: `tests/graph_search_test.cpp`（CTest の `graph_search_test`）

## 境界

| 境界                     | 役割                                 | v1 の実装                                   |
| ---------------------- | ---------------------------------- | ---------------------------------------- |
| `PolicyValueEvaluator` | 局面から事前確率と手番側の価値を得る NN の口           | `MaterialPolicyValueEvaluator`（代用品、#223） |
| `run_graph_search`     | PUCT で予算内に探索し、根の最善手を選ぶ             | Tree / Graph の切替つき                       |
| `compare_sharing`      | 同じ予算で Tree と Graph を比べ、基準との一致で判定する | 局面ごとの記録と棄却の証拠                            |

- 合法手と局面遷移は、Core（`generate_legal_moves` と `Position::after_move`）だけを使います。探索用の別の合法手生成は作りません。
- 終端判定は Core の `adjudicate_terminal_position` を使います。

## 予算

探索は次のいずれかに達したら止まります。停止理由は `GraphSearchResult::stop` に書きます。

| 予算        | フィールド                   | 0 の扱い  | 停止理由               |
| --------- | ----------------------- | ------ | ------------------ |
| NN 評価の回数  | `max_evals`（1 以上）       | 不可（例外） | `eval_limit`       |
| 格納ノード数    | `max_nodes`             | 上限なし   | `node_limit`       |
| 選択と逆伝播の回数 | `max_simulations`（1 以上） | 不可（例外） | `simulation_limit` |
| 経過時間      | `time_limit`            | 上限なし   | `time_limit`       |

- `max_simulations` は、循環や終端だけを辿って評価が増えない場合でも必ず止まるための上限です。
- 比較は、固定 NN 評価回数、固定ノード数、固定時間のいずれかで行います。時間は環境に依存するため、固定時間の結果は参考値です。

## 探索の手順

1. 根のノードを作ります。根が終端なら `terminal`、合法手が無ければ `no_legal_moves` で終えます。
2. 各反復で、根から PUCT で辺を選びます。辺の値は `Q + c_puct × P × sqrt(N+1) / (1+n)` です。`Q` は辺の平均価値、`P` は事前確率、`N` は親の訪問回数、`n` は辺の訪問回数です。同点は先頭の辺を選びます。
3. 未作成の辺では子局面を作ります。終端なら評価せず、終端価値を使います。終端でなければ NN を 1 回呼び、その価値を使います。
4. Graph では、子局面の識別子（後述）が既存ノードと一致すれば、そのノードを再利用し、評価を省きます。`transposition_hits` を 1 増やします。
5. 選んだ経路の辺と親ノードに、手番ごとに符号を反転した価値を加えます。
6. 予算に達するまで繰り返し、訪問回数が最大の根の辺を指し手にします。同数なら事前確率が大きい辺、さらに同点なら先頭の辺です。

### 局面の識別子

- 識別子は、`Position::to_sfen` から手数を除いた文字列です。盤面・手番・持ち駒が同じなら一致します。
- 手数だけが違う同一局面は、同じノードとして扱います。

### 循環

- 経路上にすでにあるノードへ戻る辺は、引分 0 として逆伝播し、`cycle_draws` を 1 増やします。
- 千日手は Core の `adjudicate_repetition` を使わず、この循環の扱いだけで近似します。これは v1 の制約です（Issue #223 の範囲で、千日手の正式な判定は後回しにします）。

## 評価器の口

- `evaluate(position, legal_moves)` は、`legal_moves` と同じ順の事前確率と、手番側の視点の価値を返します。
- 事前確率は有限かつ 0 以上で、合計が 0 より大きいこと。合計 0 の場合は一様にします。
- 価値は [-1, 1] に丸めます。有限でない値は拒否します。
- 探索は評価を呼んだ回数を `stats.evals` に数えます。評価器が自分で数える必要はありません。

## 代用評価器（v1 の既定）

- `MaterialPolicyValueEvaluator` は、事前確率を全合法手に 1/n で与えます（仮の値、#223）。
- 価値は `MaterialEvaluator` の駒の価値の差を `scale_cp` で割り、[-1, 1] に丸めます（仮の値、#223）。
- この評価器では、NN の学習や強さの比較はできません。Tree と Graph の口と計数の確認にだけ使います。

## A/B 比較と棄却の証拠

`compare_sharing` は、局面ごとに次の 3 つを走らせます。

1. 基準: Tree、`reference_budget`（`max_evals` は `budget` より大きいこと）
2. 木版: Tree、`budget`
3. DAG版: Graph、`budget`

各版の指し手が基準と一致したかを数えます。

- `graph_agreements` が `tree_agreements` 以上なら `verdict` は `adopted`、未満なら `rejected` です。
- 木版が基準と一致し、DAG版が一致しなかった局面は、`rejected_evidence` に残します。`verdict` が `adopted` でも、この記録は消しません。

### 測定の記録

| 項目                         | 意味                            |
| -------------------------- | ----------------------------- |
| `stats.evals`              | NN 評価の回数（固定 NN eval 回数の比較に使う） |
| `stats.nodes`              | 格納ノード数（メモリの代理指標）              |
| `stats.simulations`        | 選択と逆伝播の回数                     |
| `stats.transposition_hits` | 共有で評価を省いた回数（Tree は 0）         |
| `stats.cycle_draws`        | 循環を引分にした回数                    |

## 対象の局面と範囲

- 対象の局面は、将棋の `Position` だけです。Chess と Othello は、Core に対応する局面と合法手の生成が main に無いため、v1 では対象外です（前提不足）。
- 学習済みの重み、NN の読込、学習の実行は含みません。

## 範囲外

- NN の学習、重みの保存と読込、Model Hub との連携
- 千日手の正式な判定（Core の `adjudicate_repetition` を使う方式への置換）
- 時間制限での自動の比較（固定時間の比較の運用手順）
- Chess と Othello の局面アダプタ

## 未解決事項

- 千日手の正式な扱い（#223）
- 代用評価器を NN に差し替えた後の A/B 結果（#223）
- 固定時間の比較の基準（環境の差をどう扱うか）（#223）

## 関連

- [Pure Tree v1 永続形式](PURE_TREE_V1.md): 木の永続形式。DAG は持たず、複数の親は拒否します。
- [αβ探索 v1](ALPHA_BETA_SEARCH_V1.md): 評価関数の境界を共有する探索。
- [探索戦略の交換可能な境界（UCT・PUCT）（v1）](../../training/TREE_SEARCH_STRATEGY_V1.md): 木の子選択を差し替える UCT・PUCT の境界。
