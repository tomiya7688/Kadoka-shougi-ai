# 熊のリン 着手器・計測 v0

- 目的: 熊のリン（Issue #403）の関係グラフを着手器・計測・表示用データへつなぐ方式と判断理由を定めます。
- 状態: v0 実装（固定局面の試験は完了。学習、Registry 登録、GUI 接続、GTX1080 の計測は未実施）
- 最終確認日: 2026-12-28
- 関連: [関係辺 v0](RIN_GRAPH_RELATION_EDGES_V0.md)、[設計書の目次](../README.md)

## 要約

`build_full_graph` は8種の関係を持つグラフ（版 `rin_graph_schema_v1`）を作ります。`RinEngine` はそのグラフから、Raw（方策のみ）、Integrated（方策と1手先の value）、Full（反復深化の alpha-beta）の3層で着手します。合法手と終局は Core に任せます。重みは学習していないため、棋力は主張しません。

## 仕様と理由

| 項目 | 採用した仕様 | 理由と退けた案 |
| --- | --- | --- |
| KING_RELATION | 玉の升と8近傍へ利き（ATTACKS・DEFENDS）を持つ駒から、その玉の駒ノードへの辺。玉自身は除く | 攻め網と守りを1段で伝えるためです。全駒から両玉への辺は密になり「疎な関係」の仮説を外すため退けました。玉から周囲の升への辺は ADJACENT と重なるため退けました |
| GlobalNode | v0 では追加しない | 全ノードから受ける GlobalNode 1段は平均 pooling と同じ集約です。ノード列の末尾が持駒バケットである前提も保てます |
| 持駒の枚数 | `GraphNode::count` と特徴量1次元（枚数/18）を追加し、版を v1 にする | 枚数が無いと、歩1枚と3枚が同じ入力になり、相手の持駒も区別できないためです |
| value の pooling | Mean・Attention・SideAware（先手と後手の平均の差）の3方式。既定は Mean（暫定値、#403） | 実測で比べるまで既存の値を変えないためです |
| Integrated | `-value(子局面) + policy_weight * 方策の確率` の最大 | 方策と value の両方の寄与を1手で分離して見られます。`policy_weight` は暫定値 1.0（#403）です |
| Full | 方策の順に並べる反復深化の negamax alpha-beta。深さの既定は暫定値 2（#403） | 制限に当たった深さの結果は捨て、直前に完了した深さの手を返します。MCTS は学習していない value では比較の意味が薄いため退けました |
| 同点 | Raw と Integrated は Core の合法手順で先の手、Full は方策順で先の手 | 決定性を保つためです |
| value の視点 | 頭の出力は先手側。探索では後手番で符号を反転する | 既存の `value_wdl` の契約を変えないためです |
| 既定の関係 | `RinConfig` は8種すべて有効。`RelationalGnnConfig` の既定（先頭3種）は変えない | 着手器は関係グラフ全体を使う一方、単体の符号化の契約は保ちます |

## Pure / Reference

| 機械名 | 層 | 有効な関係 |
| --- | --- | --- |
| `pure_relational_gnn_v1` | Raw | 8種すべて |
| `pure_attack_graph_v1` | Raw | OCCUPIES、ATTACKS、DEFENDS |
| `pure_graph_policy_value_v1` | Integrated | 8種すべて |
| `pure_graph_guided_search_v1` | Full | 8種すべて |

## 計測と表示用データ

- 課題集 `rin_challenge_suite` は、長射線、遮蔽の除去、遠い守り、ピン形、駒打ち、玉の攻め網、疎な戦術関係の7件です。辺の有無と、関係を無効にした時の埋め込みの変化を判定します。学習していないため、着手の正しさは判定しません。
- `depth_sweep` は層数 2/4/6/8 の全ノード対距離と実効ランク（`(tr C)^2 / tr(C C)`）を返します。
- `rin_dashboard_json` は種類別のノード数と辺数、関係別の寄与、層数別の指標、構築と符号化の時間（CPU の参考値）、重ね表示用の辺を返します。Raw / Full のレーティングは対局前なので `null` です。

## 接続部分と未実施

- #205: Registry への登録とリーグ対局（Raw / Full のレーティング、CNN との比較）。
- #323: GUI の Rin Dashboard への表示。`rin_dashboard_json` を読み込む側は未接続です。
- GTX1080 の benchmark: 実装は CPU のみで、対象の機器もありません。`latency_us` は GTX1080 の値の代わりにしません（#403）。
- 学習: 重みは seed から作る初期値のままです（#403）。
- 千日手: `RinEngine` は局面履歴を使いません（#403）。
- 不正な局面（手番でない側の玉に利きがある）は、Core が例外を送出します。

## 検証

`ctest -R rin_graph_test` で、持駒の枚数の反映、3方式の pooling、7課題、Pure の4構成の合法手と決定性、ノード制限、詰み局面の投了、実効ランクの既知の値、Dashboard の項目を確認します。
