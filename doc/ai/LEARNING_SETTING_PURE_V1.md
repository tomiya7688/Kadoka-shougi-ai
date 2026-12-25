# 学習設定の純粋部分 v1

- 状態: v1 実装（unroll 長と損失の別計測の型と検査の純粋関数のみ。学習の実行と checkpoint の読み書きは未実装）
- 最終確認日: 2026-12-24
- 関連 Issue: #301（まだない世界）。関連: #498 #500（unroll 長 5 の初期比較、損失の別計測）
- 関連文書: [公式 AI「まだない世界」の manifest 純粋部分 v1](OFFICIAL_AI_MANIFEST_V1.md)、[World Model + Planning 純粋部分 v1](WORLD_MODEL_PLANNING_PURE_V1.md)

## 要約

本書は、公式 AI「まだない世界」の学習で使う unroll 長と、損失の別計測の値を検査する純粋関数を定めます。損失は policy・value・reward・consistency を別々に保持し、合算しません。学習の実行、学習基盤への接続、checkpoint の読み書きは行いません。

## 目的と非目標

- 目的: unroll 長の既定値と、損失の別計測の型を提供し、空や不正な値を検出する。
- 非目標: 学習の実行、損失の計算、重みの保存、学習基盤への接続、損失の重み付き合計。

## 公開する契約

実装は `tools/world_model_planning/include/kadoka/world_model/learning_setting.hpp` にあります。名前空間は `kadoka::world_model` です。

| 名前                          | 種類  | 内容                                                  |
| --------------------------- | --- | --------------------------------------------------- |
| `kDefaultUnrollLength`      | 定数  | unroll 長の既定値 5 です（#498 の初期比較の値）。                    |
| `LossBreakdown`             | 構造体 | `policy`・`value`・`reward`・`consistency` を別々に持ちます。      |
| `validate_learning_setting` | 関数  | unroll 長と損失を検査し、違反の説明を配列で返します。空配列なら規則を満たします。        |

## 検査規則

| 項目                                           | 規則                         |
| -------------------------------------------- | -------------------------- |
| `unroll_length`                              | 1 以上であること。上限は実測後に決めます（#301）。 |
| `policy`・`value`・`reward`・`consistency`     | 有限であり、0 以上であること。           |

## 仕様不足（飛ばした項目）

- 損失の重み付き合計。各損失の重みの仕様がないため、合計の値は作りません（仕様不足）。
- unroll 長の上限。実測後に決めるため、仕様不足です（#301）。

## テスト

`tests/learning_setting_test.cpp` で次を確かめます。

- 既定の unroll 長が 5 で、正の損失の設定は違反なしになること。
- unroll 長が 0 以下を拒否し、1 を受け入れること。
- 負・NaN・無限大の損失を拒否し、0 を受け入れること。
- 全項目が不正な場合に、違反を 5 件すべて報告すること。

## 未実装

- 損失の計算と学習の実行（依存: 学習基盤）。
- checkpoint の保存と読み込み（依存: 学習基盤）。
- unroll 長の上限の実測（#301 の実測後に決めます）。
