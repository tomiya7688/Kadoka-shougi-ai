# AIモデルメタデータ

> **正本は [AIモデルメタデータ](AI%E3%83%A2%E3%83%87%E3%83%AB%E3%83%A1%E3%82%BF%E3%83%87%E3%83%BC%E3%82%BF.md) です。** 本ページは同じ仕様の要約と対応表で、内容が食い違う場合は正本を優先します。

- 目的: 共通メタデータ `kadoka.ai_metadata.v1` の要約と、姉妹プロジェクトの対応表を示します。
- 状態: 要約ページです。正本は日本語の AIモデルメタデータ.md です。
- 最終確認日: 2026-12-05

## 要約

Kadoka Shougi AI は、姉妹プロジェクト Kadoka Othello AI および Kadoka Tetris AI と共通のメタデータ形式 `kadoka.ai_metadata.v1` を採用します。

この形式は**メタデータ**の共通契約であり、将棋ランタイムのモデルバイナリ形式ではありません。将棋固有の探索、評価、NN、定跡、学習の資産は、将棋に適した形式を引き続き使えます。

同じ仕様の既存の日本語ページは [AIモデルメタデータ](AI%E3%83%A2%E3%83%87%E3%83%AB%E3%83%A1%E3%82%BF%E3%83%87%E3%83%BC%E3%82%BF.md) です。

## 必須フィールド

```json
{
  "format": "kadoka.ai_metadata.v1",
  "model_id": "kadoka.shogi.example",
  "model_name": "Kadoka Shogi Example",
  "model_version": "0.1.0",
  "architecture": "evaluation_search",
  "game": "shogi",
  "license": "MIT"
}
```

各フィールドの意味は次のとおりです。

- `format`: 必ず `kadoka.ai_metadata.v1` とします。
- `model_id`: 機械が読む安定した識別子です。
- `model_name`: 表示名です。
- `model_version`: モデルまたはパッケージのバージョンです。
- `architecture`: 大まかなモデルの系統です。
- `game`: `shogi` とします。
- `license`: 文字列またはオブジェクトです。技術的なライセンスとモデル・キャラクターのライセンスが異なる場合はオブジェクトを使います。

## 共通の任意フィールド

- `format_version`
- `variant`（`base`、`pretrained`、`user_trained`、`external_base`、`character` など）
- `runtime_requirements`
- `search_config`
- `training_recipe`
- `dataset_provenance`
- `determinism`
- `benchmark_results`
- `source`
- `distribution`
- `created_at`

これらのフィールド名は、3つの姉妹プロジェクトすべてで同じ意味を持ちます。将棋固有のメタデータには、未知のフィールドを追加できます。

## ゲーム固有の拡張点

ゲーム固有の情報は、トップレベルの `game_extension` オブジェクトに入れます。共通項目の意味は変えません。検査は `game_extension` がオブジェクトであることだけを確認し、中身は各ゲームが決めます（META107）。

```json
"game_extension": {"shogi_eval": "nnue-like", "book": "none"}
```

## provenanceとlicense

- `dataset_provenance` は配列です。各要素は `dataset_id` を必須とし、`recipe_id`、`sha256` を推奨します（META108、META111）。
- `license` は文字列か、`technical` を持つオブジェクトです。キャラクターなどの条件を分けるときは `character` を追加します（META105、META106）。
- 外部モデルの `distribution` は `kind`、`sha256`、`source_url`、`redistribution` を残します。

## 既存manifestとの整合

`validate_metadata.py --manifest <model_manifest>` は、metadata と将棋の manifest（`kadoka.model_manifest.v1`）で重複する項目の値が一致することを確認します（META120からMETA126）。CI では同梱例を `--manifest` 付きで検査します。対応表と既定値の理由は [既定値の判断](../ai/AI_MODEL_METADATA_V1_DEFAULTS.md) にあります。

## Issue #10との関係

この形式は、#10 で説明されている同梱モデル、ダウンロードモデル、ユーザー学習モデル、外部ベースモデルに共通のメタデータ層を提供します。ダウンロード管理や学習テンプレートの実装そのものは、この形式には含まれません。

ローカルでの登録契約と互換性 API は [Model Registry v1](../model_hub/MODEL_REGISTRY_V1.md) で規定しています。

`distribution` の推奨例は次のとおりです。

```json
{"kind":"bundled"}
```

```json
{
  "kind":"external",
  "sha256":"...",
  "source_url":"...",
  "redistribution":"upstream-only"
}
```

推奨する provenance は次のとおりです。

```json
"dataset_provenance": [
  {
    "dataset_id": "...",
    "recipe_id": "...",
    "sha256": "..."
  }
]
```

## 規則

1. 実行に関しては、ランタイムやパッケージのマニフェストが引き続き正です。
2. メタデータには、大きな重み、データセット、秘密情報、マシン固有の絶対パスを含めてはいけません。
3. 両方が存在する場合、モデルの識別子とバージョンはランタイムのパッケージと一致させます。
4. ベンチマーク結果には、無効な比較を避けるための設定とハードウェアの情報を十分に含めます。
5. 外部モデルの配布元、ハッシュ、ライセンス、再配布の制約は保持します。
6. キャラクターのライセンスは、技術的なモデルやコードのライセンスと区別できる状態を保ちます。

検証済みの例は `models/examples/family_metadata.json` を参照してください。

## 姉妹プロジェクトの実装対応表

| プロジェクト       | 仕様                                                                          | 例と検証スクリプト                                                                                  | ゲーム固有のパッケージとの関係                                             |
| ------------ | --------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------ | ----------------------------------------------------------- |
| 将棋（Shougi）   | `doc/specifications/AIモデルメタデータ.md`                                          | `models/examples/family_metadata.json`、`tools/family_metadata/script/validate_metadata.py` | メタデータは、ランタイムやパッケージのマニフェストとは別に管理します。                         |
| オセロ（Othello） | `doc/family-model-metadata.md`（別リポジトリ（Kadoka Othello AI）の文書。このリポジトリには存在しない） | パッケージの `metadata.json` ファイル、`tools/family_metadata/script/validate_metadata.py`            | パッケージの `manifest.json` がメタデータを参照します。モデルのバイナリはゲームごとに固有のままです。 |
| テトリス（Tetris） | `docs/AIモデルメタデータ.md`（別リポジトリ（Kadoka Tetris AI）の文書。このリポジトリには存在しない）            | `models/examples/family_metadata.json`、`tools/family_metadata/script/validate_metadata.py` | メタデータは、Python の設定や将来の C++ ランタイム形式から独立したままです。                |

3つの検証スクリプトは、同じ形式識別子、必須の識別フィールド、対応するゲームの値を使います。オセロでは、ベンチマークの数値が有限であるかも追加で確認します。各ゲームは、固有のランタイムやパッケージのマニフェストとモデル形式を保持します。このメタデータ契約は、それらを置き換えるものではありません。
