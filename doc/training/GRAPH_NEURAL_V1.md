# グラフ・ニューラルネット（GNN）v1

- 目的: 盤面の隣接を辺とするグラフで方策と価値を学習するモデル種類 `gnn` を、CNN・Transformer と同じ入出力で使えるようにします。
- 状態: 一部実装（盤の隣接グラフと GNN 本体はテスト付き。駒の利きグラフ、同等帯の比較、遅延の測定は未実装）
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
| 駒の piece-square と attack/control グラフ（将棋・チェス） | 未実装（依存: 将棋・チェスの入力面の規約と、利きの計算） | 入力面の定義が無いため、辺の作り方を決められません。 |
| 麻雀の tile・set・discard・player 関係、テトリスの occupied-cell・component・cavity 関係 | 未実装（依存: 各ゲームの入力面の規約） | 同上。 |
| CNN・Transformer・GNN の同等の parameter 帯での比較 | 重み数の比較のみ実装（テストで確認） | 学習済みの精度の比較は、学習データと学習の実行（#428）に依存します。 |
| 同等の latency 帯での比較 | 未実装（依存: 学習済みモデルと実機での計測） | 計測環境に依存します。 |

## テスト

- `tests/learning_core_gnn_test.py`（標準ライブラリの unittest と torch を使います）
- 検査: 隣接行列の行和、近傍数（3×3 の角・辺・中央）、空の盤の拒否、出力の形、勾配が埋め込みまで届くこと、隣接しない節点が 1 層では混ざらないこと、CNN 以外の Transformer との重み数の帯、`KINDS` と未知の種類の拒否。
