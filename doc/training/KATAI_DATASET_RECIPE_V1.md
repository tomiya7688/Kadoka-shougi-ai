# かたいやつ用 Dataset Recipe v1

- 目的: 「かたいやつ」（安全性・危険手の除外を重視する AI）が学習に使う、区分と既定重みの定義を示します。
- 状態: 現行（v1、draft-1）
- 最終確認日: 2026-12-26

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

かたいやつ用 recipe は、汎用の DatasetRecipeWeight（[TRAINING_RECIPE_V1.md](TRAINING_RECIPE_V1.md)）に、かたいやつ固有の4区分と既定重みを与えたものです。

- 区分は `blunder`、`punished`、`king_safety`、`collapse` の4つです。
- 既定重みは `2.0 / 2.0 / 1.0 / 1.0` で、悪手と咎めを重めにしています。これは設計上の仮の値（#70）で、実測で調整します。
- 区分ごとの重みは `configure_katai_recipe` で上書きできます。既定は変わりません。
- 不正な入力は `invalid_argument` で拒否します。
- 各区分は登録済みの固定 revision（dataset_id と dataset_revision の組）を指す必要があり、`validate_katai_recipe_provenance` で照合します。

## 区分

| 区分          | 意味               | 既定重み          |
| ----------- | ---------------- | ------------- |
| blunder     | 悪手（評価が大きく下がった手）  | 2.0 仮の値（#70） |
| punished    | 咎め（悪手の後に相手が得る利得） | 2.0 仮の値（#70） |
| king_safety | 玉の安全性に関わる局面      | 1.0 仮の値（#70） |
| collapse    | 形勢が崩れた局面         | 1.0 仮の値（#70） |

区分名は `katai_categories()` で取得します。

## 検証

次の条件をすべて満たす場合にのみ有効です。

- 区分名が上の4つのいずれかであること。
- 同じ区分名が2回以上現れないこと（重みの二重計上を防ぐため）。
- 重みが有限かつ 0 以上であること。
- 全ての重みの合計が 0 より大きいこと。

違反すると `invalid_argument` を送出します。

## 上書き

`configure_katai_recipe(overrides)` は、既定 recipe を複製し、指定された区分の重みだけを置き換えて検証します。元の既定 recipe は変わりません。未知の区分名は拒否します。

## 来歴（provenance）

各区分の `dataset_revision` が、登録済みの固定 revision（`DatasetRegistryReference`）と一致することを `validate_katai_recipe_provenance` で確認します。空の revision、未登録の組、未知の区分は `invalid_argument` で拒否します。既定 recipe の revision `draft-1` は仮の値（#70）です。登録した実際の revision に差し替えるまでは、照合は登録一覧を与えた場合にだけ成功します。

## 実装場所

- 宣言: `tools/training_recipe/include/kadoka/training/katai_recipe.hpp`
- 実装: `tools/training_recipe/src/katai_recipe.cpp`
- テスト: `tests/katai_recipe_test.cpp`（CMake の `katai_recipe_test`。既定・上書き・検証・来歴照合を含む）

## 未対応

- 一部の区分だけを含むレシピは、現在の検証では拒否しません（既定は全4区分を必ず含む形で作るため。仕様上の要求が出たら別 Issue で扱います）。重複する区分名は拒否します。
- 既定 revision `draft-1` の実 revision への差し替え。未実装（依存: 番号未確認）。仮の値（#70）。
- 既定重みの実測による調整。未実装（依存: 番号未確認）。仮の値（#70）。

## 仕様不足（#70）

- 未実装（依存: 番号未確認）: 登録済みdatasetの実revision確定。確定まで既定 `draft-1` は仮の値（#70）で、来歴照合は登録一覧を与えた場合だけ成功します。
- 未実装（依存: 番号未確認）: 同一条件の未学習評価による既定重みの実測。採用条件の閾値は実測後に定義します。
- 依存しない完了条件（既定recipe・重み上書き・テスト）は実装済みです。
