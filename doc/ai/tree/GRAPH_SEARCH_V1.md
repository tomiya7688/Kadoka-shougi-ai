# Monte-Carlo Graph Search v1（transposition 共有の A/B 測定）

- 目的: 木探索と、同じ局面のノードを共有する Monte-Carlo Graph Search を同じ予算で比べ、NN評価回数・ノード数・重複評価・探索品質を測る探索器と判定規則を定義します。
- 状態: v1 仕様（ゲーム非依存の部分。局面アダプタと NN 評価器は未実装）
- 最終確認日: 2026-12-24

## 要約

同じ局面へ複数の経路から届くとき、木版は経路ごとにノードを作って同じ局面を何度も評価します。graph版は局面ごとに1つのノードを共有し、評価を重ねません。本仕様は両方式を同じ予算で動かし、悪化した場合は理由を rejected evidence として残す規則を定めます。将棋・チェス・オセロへの適用は、局面アダプタと NN 評価器が入った後に行います（依存: 局面アダプタ、NN評価器）。

## 対象読者と使い方

探索器を組み込む C++ 開発者向けです。`run_ab` に `Game`（合法手・終局・評価の実装）、予算、設定を渡すと、木版とgraph版の結果と判定が返ります。`format_evidence_line` で1行の記録を作り、rejected の行を保存します。

## 配置

- 公開ヘッダー: `tools/pure_graph_search/include/kadoka/graph_search/graph_search.hpp`
- 合成ゲーム: `tools/pure_graph_search/include/kadoka/graph_search/synthetic_dag.hpp`
- 実装: `tools/pure_graph_search/src/`
- テスト: `tests/pure_graph_search_test.cpp`（CMake の `kadoka_pure_graph_search_test`）

## ゲームの前提

`Game` は非巡回の有向グラフを表します。局面の識別子（`StateKey`）が同じなら同じ局面として扱い、graph版はこれで共有します。非終局の局面には合法手が1つ以上必要です。循環や合法手の無い非終局局面は契約違反として `std::logic_error` になります。値は手番側の視点で、-1 以上 1 以下です。

## 探索方式

- 選択: 未訪問の辺を番号順に先に試し、全て訪問済みなら UCB（子の平均値の親の視点 + `exploration` × √(ln 親の訪問数 / 子の訪問数)）が最大の辺を選ぶ。同点は番号の小さい方。
- 展開と評価: 非終局の葉で合法手を展開し、`evaluate` を1回呼ぶ（評価回数）。終局の葉は `terminal_value` を使い、評価しない。
- 逆伝播: 経路の全ノードに訪問を1回加え、値を加えてから符号を反転する。
- 木版: 辺を初めて通る時に必ず新しいノードを作る。同じ局面でも経路が違えば別のノードになる。
- graph版: 局面の識別子でノードを探し、あれば共有する。新しい局面だけノードを作る。

graph版の重複評価は、構造上 0 になります。木版では同じ局面を別の経路で評価すると、重複評価として数えます。

## 予算

同じ `SearchBudget` を両方式に渡します。反復（`max_iterations`、1以上が必要）、評価回数（`max_evaluations`）、ノード数（`max_nodes`）、時間（`max_milliseconds`）の順に確かめ、最初に尽きたものを `stop_reason` に記録します。0 はその項目の上限なしを表します。

判定に使うのは評価回数・ノード数・重複評価・regret です。反復回数は両方式で同じ予算になるため判定しません。時間は実行ごとに変わるため、判定には使わず、記録のための `elapsed_ms` として残すだけにします。固定時間での A/B は、将棋などの実局面で測定するときに行います。

## 測定値

`SearchResult` に次の値を含みます。

- `iterations`、`evaluations`: 反復回数と NN 評価回数
- `duplicate_evaluations`、`unique_states_evaluated`: 重複評価と、評価した相異なる局面数
- `node_count`、`edge_count`: memory の代理指標
- `root_moves`: 根の合法手ごとの訪問回数と平均値
- `has_move`、`best_move`、`best_child`: 最善手（訪問回数が最大、同点は番号の小さい方）

`ExactSolver` は小さなゲームの最適値を全探索で求め、探索品質の基準に使います。手の regret は、根の最適値と選んだ手の値の差（0 以上）です。合法手が得られない場合は 2 とします（値域の最大の差）。

## 判定（rejected evidence）

graph版が次のどれかに当てはまると、悪化として理由を残し、`rejected` にします。

1. NN 評価回数が木版より多い
2. ノード数が木版より多い
3. 重複評価が木版より多い
4. regret が木版より大きい（許容誤差 1e-12）

理由が1つも無ければ採用です。悪化した結果は捨てず、`format_evidence_line` の1行として残します。その行は `append_evidence_line` で追記専用のファイルの末尾に加えます。既存の行は書き換えず、改行を含む行は拒否します。行の形式は `case=... verdict=rejected|accepted` に続けて、方式ごとの測定値と `reasons=` を key=value で並べたものです。

## 既定値

- `exploration` = √2（1.4142135623730951）: UCT の標準値です。値域を [-1, 1] に揃えた上での調整は未実施です（依存: 実局面での測定）。
- 合成ゲームの既定値（種 1、4層、幅 4、分岐 3）: テストで transposition が起きることを確かめるための形であり、強さの比較には使いません。

## 合成ゲーム

`SyntheticLayeredDag` は層状の合成ゲームです。根は層 0、終局は層 `layers` にあります。合法手と評価値は決定的な擬似乱数で決めるため、同じ形からは同じゲームができます。評価値（NN評価の代わり）と終局値は、どちらも 0.001 刻みの -1 以上 1 以下の値です。

既知の限界: 既定の形では、根の子の最適値が互いに一致して regret が 0 になることが多く、regret で方式の差を見る力は弱いです（検証では 64 件中 1 件だけ regret が 0 でない結果になりました）。そのため、品質の判定は実局面の測定で確かめます。

## 範囲外（未実装）

- 将棋・チェス・オセロの局面アダプタ（依存: 局面アダプタ）
- NN 評価器と Policy/Value の接続（依存: NN評価器）
- 固定時間での A/B 測定の実行（依存: 実局面の探索）
- 測定結果を保存する対局ハーネスと CLI（依存: 実局面の探索）
- Neural Search の Policy 補正と、tree 版の PUCT（PURE_TREE_V1 の範囲外）

関連: [Pure Tree v1 永続形式](PURE_TREE_V1.md)、[αβ探索 v1](ALPHA_BETA_SEARCH_V1.md)
