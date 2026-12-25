# グラフ・ニューラルネット（GNN）v1

- 目的: 盤面の隣接を辺とするグラフで方策と価値を学習するモデル種類 `gnn` を、CNN・Transformer と同じ入出力で使えるようにします。
- 状態: 一部実装（盤の隣接グラフ、任意の辺からの隣接行列、GNN 本体はテスト付き。駒の利きグラフ、同等帯の精度比較、遅延の測定は未実装。未決の仕様は下の「仕様不足（#266）」節）
- 最終確認日: 2026-12-23
- 関連: [Issue #266](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/266)、親 [#205](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/205)、共通学習基盤 [#428](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/428)、[Trainer v1](TRAINER_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

盤の各マスを節点とし、隣接する 8 マスを辺とします。節点は隣接の平均メッセージを受け取って更新し、最後に方策（マスごとのロジット）と価値（全体の平均）を返します。入力は CNN・Transformer と同じ `(C, H, W)` の面なので、同じ `ModelSpec` で比べられます。

## 実装

| 名前 | 場所 | 役割 |
| --- | --- | --- |
| `grid_adjacency(h, w)` | `tools/learning_core/models.py` | 8 近傍と自分自身を辺とし、行和が 1 になるように正規化した `(H*W, H*W)` 行列を返します。 |
| `GNNPV` | `tools/learning_core/models.py` | 埋め込み、`depth` 回のメッセージ伝播（隣接行列との積）と更新、FFN、方策ヘッド、価値ヘッドを持ちます。 |
| `kind = "gnn"` | `build_model`、`KINDS` | `learning_core.trainer` の `--kind gnn` で選べます。 |
| `edge_adjacency(num_nodes, edges)` | `tools/learning_core/models.py` | 任意の無向の辺の一覧から、自己ループ付きで正規化した隣接行列を作ります。駒の利きなど関係グラフの共通の入口です（辺の作り方は各ゲームの規約が決まるまで呼び出し側が決めます）。 |
| `count_parameters(model)` | `tools/learning_core/models.py` | 学習する重みの総数を返します。比較の帯に使います。 |

## 規則

- 節点の数は `H*W`、特徴は入力の `C` 面です。1 層ごとに、メッセージ `A · relu(W_m z)`、更新 `z + relu(W_u [z, m])`、FFN、層正規化の順に行います。
- 隣接行列は学習しない固定の buffer です。
- 層の重み数は、同じ `width` と `depth` の Transformer と同程度になるように、FFN（4 倍幅）を持ちます。8×8・width 64・depth 4 では GNN が約 20 万、Transformer が約 22 万の重みです（テストで比が 0.5 から 2.0 の間に入ることを確認します）。
- 盤の大きさが 1 未満のときは `ValueError` にします。

## 範囲

| 項目 | 状態 | 依存・理由 |
| --- | --- | --- |
| 盤面の 8 近傍グラフ（Othello の cell adjacency に使える） | 実装済み | - |
| 任意の辺の一覧から隣接行列を作る共通の入口（`edge_adjacency`） | 実装済み | 辺の中身は各ゲームの規約に依存します。 |
| 駒の piece-square と attack/control グラフ（将棋・チェス） | 未実装（依存: 将棋・チェスの入力面の規約と、利きの計算） | 入力面の定義が無いため、辺の作り方を決められません。 |
| 麻雀の tile・set・discard・player 関係、テトリスの occupied-cell・component・cavity 関係 | 未実装（依存: 各ゲームの入力面の規約） | 同上。 |
| CNN・Transformer・GNN の同等の parameter 帯での比較 | 重み数の比較のみ実装（テストで確認） | 学習済みの精度の比較は、学習データと学習の実行（#428）に依存します。 |
| 同等の latency 帯での比較 | 未実装（依存: 学習済みモデルと実機での計測） | 計測環境に依存します。 |

## テスト

- `tests/learning_core_gnn_test.py`（標準ライブラリの unittest と torch を使います）
- 検査: 任意の辺からの隣接行列（行和、対称性、自己ループ、空の辺、範囲外の拒否）、隣接行列の行和、近傍数（3×3 の角・辺・中央）、空の盤の拒否、出力の形、勾配が埋め込みまで届くこと、隣接しない節点が 1 層では混ざらないこと、CNN 以外の Transformer との重み数の帯、`KINDS` と未知の種類の拒否。

## 仕様不足（#266）

次の項目は、入力面の規約や計測環境が決まっていないため、推測で実装せず未実装のままにします。

| 項目 | 不足している仕様 | 影響する作業 |
| --- | --- | --- |
| 将棋・チェスの piece-square と attack/control 辺 | 駒の種類・持ち駒・利きの入力面（チャンネルの並びと意味）が未定義。 | `edge_adjacency` に渡す辺の作り方を決められません。 |
| 麻雀の tile・set・discard・player 関係 | 牌・副露・捨て牌の入力面が未定義。 | 関係グラフの辺と節点の対応を決められません。 |
| テトリスの occupied-cell・component・cavity 関係 | 盤の入力面と連結成分・空洞の定義が未定義。 | 同上。 |
| CNN・Transformer・GNN の同等の latency 帯での比較 | 計測に使う実機と、学習済みモデルの入出力の計測条件が未定義。 | 遅延の測定を実施できません（学習の実行は #428 に依存）。 |
| 同等の parameter 帯での精度比較 | 学習データと学習の実行（#428）が無いため、精度を比べられません。 | 重み数の比較のみ実施済みです。 |
