# かたいやつ用 Dataset Recipe v1

- 目的: 「かたいやつ」（安全性・危険手の除外を重視する AI）が学習に使う、区分と既定重みの定義を示します。
- 状態: 現行（v1、draft-1）
- 最終確認日: 2026-12-17

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

かたいやつ用 recipe は、汎用の DatasetRecipeWeight（[TRAINING_RECIPE_V1.md](TRAINING_RECIPE_V1.md)）に、かたいやつ固有の4区分と既定重みを与えたものです。

- 区分は `blunder`、`punished`、`king_safety`、`collapse` の4つです。
- 既定重みは `2.0 / 2.0 / 1.0 / 1.0` で、悪手と咎めを重めにしています。これは設計上の仮の値で、実測で調整します（仮の値: #70）。
- 区分ごとの重みは `configure_katai_recipe` で上書きできます。既定は変わりません。
- 不正な入力は `invalid_argument` で拒否します。

## 区分

| 区分          | 意味               | 既定重み          |
| ----------- | ---------------- | ------------- |
| blunder     | 悪手（評価が大きく下がった手）  | 2.0（仮の値: #70） |
| punished    | 咎め（悪手の後に相手が得る利得） | 2.0（仮の値: #70） |
| king_safety | 玉の安全性に関わる局面      | 1.0（仮の値: #70） |
| collapse    | 形勢が崩れた局面         | 1.0（仮の値: #70） |

区分名は `katai_categories()` で取得します。

## 検証

次の条件をすべて満たす場合にのみ有効です。

- 区分名が上の4つのいずれかであること。
- 重みが有限かつ 0 以上であること。
- 全ての重みの合計が 0 より大きいこと。

違反すると `invalid_argument` を送出します。

## 上書き

`configure_katai_recipe(overrides)` は、既定 recipe を複製し、指定された区分の重みだけを置き換えて検証します。元の既定 recipe は変わりません。未知の区分名は拒否します。

## 実装場所

- 宣言: `tools/training_recipe/include/kadoka/training/katai_recipe.hpp`
- 実装: `tools/training_recipe/src/katai_recipe.cpp`
- テスト: `tests/katai_recipe_test.cpp`（CMake の `katai_recipe_test`）

## 未対応

- 重複する区分名や、一部の区分だけを含むレシピは、現在の検証では拒否しません。仕様上の要求が出たら別 Issue で扱います。
- 既定重みの実測による調整（仮の値: #70）。
