# 公式 AI「まだない世界」の manifest 純粋部分 v1

- 状態: v1 実装（manifest の型と検査の純粋関数のみ。学習・checkpoint の読み込み・League 登録は未実装）
- 最終確認日: 2026-12-24
- 関連 Issue: #301（まだない世界）。関連: #498 #500（representation・dynamics・prediction の別 version 化）
- 関連文書: [World Model + Planning 純粋部分 v1](WORLD_MODEL_PLANNING_PURE_V1.md)、[Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)

## 要約

本書は、公式 AI「まだない世界」の定義と版の情報を保持する manifest の型と、その規則の検査を定めます。汎用 World Model preset とは名前で区別し、manifest の名前が公式 AI の名前と一致することを要求します。検査は純粋関数で、ファイル・checkpoint・学習基盤には触れません。

## 目的と非目標

- 目的: 公式 AI の名前、書式の版、個体の版、representation・dynamics・prediction の版、checkpoint の識別子、先読みの深さを 1 つの型で保持し、空や不正な値を検出する。
- 非目標: manifest のファイル読み書き、checkpoint の実在確認、学習設定、Standard 構成の値、League への登録。

## 公開する契約

実装は `tools/world_model_planning/include/kadoka/world_model/official_ai_manifest.hpp` にあります。名前空間は `kadoka::world_model` です。

| 名前                       | 種類  | 内容                                                       |
| ------------------------ | --- | -------------------------------------------------------- |
| `kOfficialAiName`        | 定数  | 公式 AI の名前「まだない世界」です。                                     |
| `kManifestSchemaVersion` | 定数  | manifest の書式の版です。現在は 1 です。                                |
| `OfficialAiManifest`     | 構造体 | 名前、書式の版、各版、checkpoint の識別子、先読みの深さを持ちます。                  |
| `validate_manifest`      | 関数  | 規則に違反する項目の説明を配列で返します。空配列なら規則を満たします。                      |

## 検査規則

| 項目                                          | 規則                                  |
| ------------------------------------------- | ----------------------------------- |
| `name`                                      | `kOfficialAiName` と一致すること。             |
| `manifest_version`                          | `kManifestSchemaVersion` と一致すること。      |
| `planning_depth`                            | 1 以上であること。上限は実測後に決めます（#301）。         |
| `ai_version`、各 `*_version`、`checkpoint_id` | 空でなく、空白だけでもないこと。                    |

## 既定値の根拠

- 先読みの深さの既定値は `kDefaultPlanningDepth`（5）です。#498 の unroll 長 5 に合わせた値で、実測後に見直します（#301）。
- 深さ 0 は先読みを行わないため、公式 AI の manifest としては許しません。

## テスト

`tests/official_ai_manifest_test.cpp` で次を確かめます。

- 全項目が正しい manifest は違反なしになること。
- 名前と書式の版の不一致を拒否すること。
- 深さが 0 以下を拒否し、1 を受け入れること。
- 空と空白だけの版・checkpoint の識別子を拒否すること。
- 全項目が不正な場合に、違反を 8 件すべて報告すること。

## 仕様不足（飛ばした項目）

以下は #301 の完了条件のうち、仕様が足りないため本書では実装しません。推測で値を作らず、仕様が決まった時点で別途扱います。

- Standard baseline（GTX1080 級の Standard 構成の具体的な値）。仕様不足。
- 強さ改善 loop の判定閾値。#301 の本文で「閾値は実測後に定義する」とあるため、仕様不足。

## 未実装

- manifest の読み書きと、checkpoint の実在確認（依存: 学習基盤）。
- 学習・推論の設定と checkpoint の読み込み（依存: 学習基盤）。
- League 登録と benchmark（依存: Core と League 基盤）。
- 先読みの深さの上限（#301 の実測後に決めます）。
