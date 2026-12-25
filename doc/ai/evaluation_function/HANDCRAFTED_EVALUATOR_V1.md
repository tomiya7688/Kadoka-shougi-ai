# Handcrafted Evaluator v1 補助部品

- 目的: 手作りの評価関数が、局面の段階（序盤から終盤）と、評価値の内訳を取得できるようにする補助部品の仕様を定めます。
- 状態: v1 仕様（段階・内訳の純粋関数を実装済み。評価関数の本体への組み込みと重みの段階補間は未実装）。
- 最終確認日: 2026-12-24

## 要約

段階（game phase）は、盤上と両者の持ち駒にある玉以外の駒の総数から、0 から 1 の連続値を求めます。1 が序盤、0 が終盤です。評価内訳（EvaluationBreakdown）は、駒割と玉安全点の差と合計を返します。どちらも局面を変更せず、評価関数の本体（`MaterialEvaluator` と `KingSafetyEvaluator`）の値を再利用します。

## 対象と境界

- 実装は `tools/handcrafted_evaluator`（ライブラリ `kadoka_shogi_handcrafted_evaluator`）にあります。名前空間は `kadoka::handcrafted_evaluator` です。
- 評価値の定義は `tools/alpha_beta` の評価関数に従います。この部品は評価値を変えません。
- 段階は探索の hot path では使いません。観測、重み補間の入力、デバッグに使います。

## 段階

- 非玉駒数 `n` を、序盤の基準 `opening_piece_count`（既定 38。平手の両者の非玉駒）と終盤の基準 `endgame_piece_count`（既定 10。仮の値、Issue #206）の間で正規化します。
- `段階 = clamp((n - endgame) / (opening - endgame), 0, 1)` です。
- 中盤の重みは `1 - 段階` を使うと、線形補間で決まります。

## 内訳

| 項目 | 意味 |
| --- | --- |
| `material` | 駒割（`MaterialEvaluator` の値） |
| `king_safety` | 玉安全点の差（合計から駒割を引いた値） |
| `total` | 評価値の合計（`KingSafetyEvaluator` の値） |

`total` は `material` と `king_safety` の和です。

## テスト

`kadoka_handcrafted_evaluator_test` は次を検査します。

- 平手の非玉駒数が 38 で、持ち駒を含めて数えること。
- 段階が序盤で 1、終盤で 0、中央で 0.5 になり、範囲外は 0 か 1 に収まること。
- 負の駒数や、開始の基準が終了の基準以下の設定を `std::invalid_argument` で拒否すること。
- 平手の内訳が 0 で、持ち歩1枚の局面で駒割が 100、玉安全点の差が 0 になり、合計が和に一致すること。

## 未実装

- 段階による重みの補間を評価関数の本体へ組み込むこと。依存: 段階ごとの重みの定義（仕様は未確定）。
- 駒の活性・利き・ぶら下がりなどの追加の特徴と、その内訳への追加。依存: 特徴ごとの仕様と検査。
- 内訳の詳細化（debug / GUI 用の要求時だけ詳しく取得する仕組み）。依存: 観測側の要求（仕様は未確定）。
