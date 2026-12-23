# Gumbel 探索の純粋部分（Gumbel top-k・Sequential Halving）（v1）

- 目的: 少ない探索回数で方策を改善する Gumbel 型探索（Gumbel AlphaZero / Gumbel MuZero）のうち、NN に依存しない純粋部分の仕様を定めます。
- 状態: 一部実装（純粋部分はテスト付き、CMake に登録済み。NN の学習本体は未実装で、依存: 学習基盤）
- 最終確認日: 2026-12-23
- 親ページ: [探索戦略の交換可能な境界（UCT・PUCT）（v1）](TREE_SEARCH_STRATEGY_V1.md)
- 関連 Issue: #232

> **この文書は日本語正本（canonical document）です。**

## 要約

探索予算が小さい（シミュレーション数が少ない）時にも方策を改善するため、根局面の候補を Gumbel 付きのスコアで選び、Sequential Halving で予算を候補に配分して絞り込みます。この文書の範囲は、Gumbel 値のサンプリング、Gumbel top-k による候補選び、完了 Q 値（未訪問の補完）、Sequential Halving による絞り込みです。評価関数（NN）は呼び出し側から関数として受け取り、この文書では学習や推論の方法を定めません。

## 範囲

- 対象: `sample_gumbels`（標準 Gumbel 分布の乱数）、`gumbel_top_k`（logits + Gumbel の上位 k 個）、`completed_q`（未訪問を混合価値 v_mix で補う）、`sigma`（方策改善のスコア項）、`sequential_halving`（予算内の候補絞り込み）。
- 対象外: NN の学習本体（依存: 学習基盤）、探索木の展開と合法手の生成、対局での比較評価（PUCT との固定予算比較）、Gumbel MuZero の潜在空間モデル。

## インターフェース

| 名前                                                                                 | 役割                                                                                                       |
| ---------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------- |
| `GumbelConfig`                                                                     | 完了 Q 値の係数。`c_visit` の既定は 50、`c_scale` の既定は 1.0（Gumbel AlphaZero 論文の既定値）です。                               |
| `sample_gumbels(count, rng)`                                                       | 開区間 (0,1) の一様乱数から `-log(-log(u))` を作ります。                                                                 |
| `gumbel_top_k(logits, gumbels, k)`                                                 | `logits + gumbels` の降順（同点は添字の小さい順）で上位 `min(k, 行動数)` 個を返します。                                              |
| `completed_q(logits, visits, q, root_value)`                                       | 訪問済みの行動は平均 Q、未訪問の行動は `v_mix = (root_value + N・Σπq/Σπ) / (1 + N)` を返します。π は logits の softmax、N は訪問数の合計です。 |
| `sigma(q, max_visits, config)`                                                     | `(c_visit + max_visits) * c_scale * q` を返します。                                                            |
| `sequential_halving(logits, gumbels, root_value, budget, top_k, config, evaluate)` | 候補を絞り込み、`HalvingResult`（選んだ行動、訪問回数、平均 Q、使用回数）を返します。                                                      |

## 規則

- Sequential Halving の候補数は `m = min(top_k, 行動数)` です。段数は `ceil(log2 m)` です。
- 各段では、残りの候補それぞれに `max(1, budget / (段数 * 残り数))` 回ずつ評価します。使用回数は予算を超えません。
- 各段の後、スコア `g + logits + sigma(完了Q)` の降順で、残りの半分（切り上げ）を残します。
- 残りが1つになるか予算が尽きたら、残りのうちスコア最大の行動を選びます。候補が1つなら評価しません。
- 評価関数の戻り値は有限でなければ拒否します。不正な入力（長さ不一致、非有限値、`budget` や `top_k` が0）は `invalid_argument` で拒否します。
- 乱数は呼び出し側の `std::mt19937_64` を使い、同じ seed で同じ結果になります。

## 決めた値と根拠

- `c_visit = 50`、`c_scale = 1.0`: Gumbel AlphaZero 論文の既定値です。本リポジトリに Gumbel 系の既存値はありません。
- 段あたりの配分は論文の `budget / (log2 m * 残り数)` に合わせます。端数は切り捨て、最低1回です。

## 未実装

- NN の学習本体と、学習で得た logits・価値を使う接続（依存: 学習基盤）。
- PUCT との固定シミュレーション数・固定時間での比較（対局評価）。
- Gumbel MuZero の潜在空間モデルへの接続。
