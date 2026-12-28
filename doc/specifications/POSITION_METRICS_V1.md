# 局面の評価項目コマンド Position Metrics v1

- 目的: 将棋の局面1つについて、駒損（material）と玉の周囲の利き数（king_safety）を整数で出す外部コマンドの入出力を定めます。
- 状態: 現行
- 最終確認日: 2026-12-18
- 関連: [evaluation_terms.hpp](../../tools/alpha_beta/include/kadoka/alpha_beta/evaluation_terms.hpp)、[analysis_record.py](../../tools/league_learning/analysis_record.py)

> **この文書は日本語正本（canonical document）です。** コマンドの仕様については、この日本語版を正として扱います。

## 要約

`kadoka_position_metrics` は、標準入力の SFEN 1行を読み、`--term` で選んだ項目の値を整数1つで標準出力に返します。`material` は既存の `MaterialTerm`（駒の固定の価値表）を使います。`king_safety` は評価関数に依存しない固定の定義で、局面だけから決まります。`king_safety` の値は手番側の玉の周囲の利き数（0〜8）で、符号や指した側の視点への変換は呼び出し側（解析記録のツール）が行います。

## 入力

- 標準入力: SFEN 1行（手番・持ち駒・手数を含む標準の SFEN）。例: `lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1`
- 引数: `--term material` または `--term king_safety`（必須）

## 出力

- 標準出力: 整数1つと改行。
- 終了コード: 成功は 0、引数が不正・局面が読めない場合は 1。理由は標準エラーに書きます。

## 項目の意味

| 項目 ID         | 利用する仕組み                                                  | 意味                                                                                                |
| ------------- | -------------------------------------------------------- | ------------------------------------------------------------------------------------------------- |
| `material`    | `MaterialTerm`                                           | 手番側の駒の価値の合計から相手側の合計を引いた値（手番側の視点）。                                                                 |
| `king_safety` | `is_square_attacked`（`engine/include/kadoka/attack.hpp`） | 手番側の玉の周囲8マス（盤内のマスのみ）のうち、相手の駒が利いているマスの数。0〜8の整数。1マスに複数の利きがあっても1と数えます。玉の周囲の利きだけで決まり、評価関数（AI）に依存しません。 |

`king_safety` で手番側の玉が盤上に無い局面は、値を決められないため終了コード 1 になります。

平手の初期局面では、どちらも 0 になります。初期局面は後手の駒の利きが先手の玉の周囲8マスに届かないためです。

## 使い方の例

解析記録の `--material-cmd` と `--king-safety-cmd` に渡します。解析記録のツールは指した後の局面を標準入力に渡し、指した側の値へ変換します。

```sh
# 解析記録の --material-cmd に渡す例（局面は標準入力から読まれる）
kadoka_position_metrics --term material
# --king-safety-cmd に渡す例
kadoka_position_metrics --term king_safety
```

ビルドは CMake のターゲット `kadoka_position_metrics` で行います。
