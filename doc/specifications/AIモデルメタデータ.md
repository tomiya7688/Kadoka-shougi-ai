# AIモデルメタデータ

- 目的: 共通メタデータ `kadoka.ai_metadata.v1` の必須フィールドと規則を定めます。
- 状態: 現行仕様（正本）です。
- 最終確認日: 2026-12-28

## この文書の目的

`kadoka.ai_metadata.v1` は、Kadoka Shougi AI、Kadoka Othello AI、Kadoka Tetris AIで共有するモデル・AIの横断メタデータ形式です。Model Hub、AI作成ツール、学習、ベンチマークが、ゲーム固有のモデル形式を読み解かずに識別情報や出典を扱えるようにします。

これは実行用のruntime/package manifest、重み、探索設定を置き換えません。ゲームごとの実行形式は各プロジェクトで決めます。

## 必須項目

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

| 項目              | 意味                                         |
| --------------- | ------------------------------------------ |
| `format`        | `kadoka.ai_metadata.v1` 固定                 |
| `model_id`      | 安定した機械可読ID                                 |
| `model_name`    | 表示名                                        |
| `model_version` | モデルまたはpackageの版                            |
| `architecture`  | AI方式の大分類                                   |
| `game`          | `shogi`、`othello`、`tetris` のいずれか           |
| `license`       | ライセンス文字列。技術モデルとキャラクター等の条件が異なる場合はobjectで分ける |

## 共通optional項目

以下の項目を必要に応じて記録します。各兄弟repoで共通名の意味を変えず、未知のゲーム固有項目は許可します。

- `format_version`, `variant`
- `runtime_requirements`, `search_config`
- `training_recipe`, `dataset_provenance`
- `determinism`, `benchmark_results`
- `source`, `distribution`, `created_at`

metadataには重み、dataset、secret、端末固有の絶対パスを入れません。外部モデルはsource、hash、license、再配布条件を残します。benchmarkは比較条件を再現できる設定・hardware情報を含めます。

## 検証と型の規則

検査は `tools/family_metadata/script/validate_metadata.py` が行います。CI では `--game shogi` と `--manifest models/examples/model_manifest_v1.json` を付けて `models/examples/family_metadata.json` を検査します。単体テストは `tests/family_metadata_test.py` です。

| 項目                                                                                                              | 型・規則                                                                                       | エラーコード          |
| --------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------ | --------------- |
| `format_version`、`variant`、`created_at`                                                                         | 空でない文字列。`created_at` は実在する日付の `YYYY-MM-DD`                                                 | META112、META110 |
| `runtime_requirements`、`search_config`、`training_recipe`、`determinism`、`source`、`distribution`、`game_extension` | オブジェクト                                                                                     | META107         |
| `dataset_provenance`、`benchmark_results`                                                                        | 配列。`dataset_provenance` の各要素は `dataset_id` を持つオブジェクト                                       | META108、META111 |
| 全体                                                                                                              | 端末固有の絶対パス（`/`、`~/`、`C:\`、UNC、`file://`。文中に埋め込んだものを含む）を入れない。`http://`、`https://` の URL は対象外 | META109         |

## ゲーム固有の拡張点

ゲーム固有の情報は、トップレベルの `game_extension` オブジェクトに入れます。共通項目の意味は変えず、`game_extension` の中身は各ゲームが決めます。検査は `game_extension` がオブジェクトであることだけを確認します。`game_extension` 以外の未知のトップレベル項目も許可します。

```json
"game_extension": {"shogi_eval": "nnue-like", "book": "none"}
```

## provenanceとlicense

- `dataset_provenance` は出自の配列です。各要素は `dataset_id` を必須とし、`recipe_id`、`sha256` を推奨します。
- `license` は文字列か、`technical` を持つオブジェクトです。キャラクターの条件を分けるときは `character` などを追加します。
- 外部モデルの `distribution` は `kind`、`sha256`、`source_url`、`redistribution` を残します。

## 既存manifestとの関係

metadataはモデルの識別、由来、要求環境、再現性、license、benchmarkを記録します。AI package/runtime manifestは実行時に何をどうloadするかを定義します。両者を混同せず、同じ情報を重複管理する場合はIDとversionの一致を確認します。

重複する項目（`model_id`、`model_version`、`architecture`と`model_type`、`license`、`source.repository`と`source_reference`、`runtime_requirements.runtime`と`runtime_id`、`distribution.kind`と`source_kind`）は、`validate_metadata.py --manifest <model_manifest>` で値の一致を検査します（META120からMETA126）。`--manifest`のファイルが`schema`に`kadoka.model_manifest.v1`を持つオブジェクトでない場合は、META127で失敗します。対応と既定値の理由は[既定値の判断](../ai/AI_MODEL_METADATA_V1_DEFAULTS.md)にまとめます。

将棋側のModel Registry manifest（`kadoka.model_manifest.v1`）は[Model Registry v1](../model_hub/MODEL_REGISTRY_V1.md)で定めます。C++の`ModelManifest`はこのschemaを読み書きするため、上の対応表はC++側にも当てはまります。この共通metadataはpackageの横断情報を受け持ち、downloadやRegistry APIは扱いません。metadataファイルをpackageへ同梱して取得・登録する経路への接続は未実装です（依存: #10）。

### ほかの将棋manifestとの整合確認

将棋側のほかのmanifestも確認しました。metadataと意味が重なる項目は次のとおりです。自動検査は、モデル1件を表す`kadoka.model_manifest.v1`だけを対象にします。

| manifest                                                                       | metadataと重なる項目                                  | 扱い                                                                                                                                                        |
| ------------------------------------------------------------------------------ | ----------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------- |
| [`kadoka.ai_package_manifest_permissions`](AI_PACKAGE_MANIFEST_PERMISSIONS.md) | `resources`の`runtime`が`runtime_requirements`に近い | 実行時に要求する権限と資源はpermissions側を正とします。`runtime`は推論の実行環境名（例: `onnxruntime-1.18`）で、`runtime_requirements.runtime`（model manifestの`runtime_id`）とは意味が違うため、一致を求めません |
| [`kadoka.best_manifest.v1`](../ai/KADOKA_BEST_MANIFEST_V1.md)                  | `model`の`id`、`version`                          | `model`を指定する構成では、参照先のmetadataの`model_id`、`model_version`と同じ値を書きます。構成は複数の参照を持つため、`--manifest`の対象外です                                                        |
| [`kadoka.preset_manifest`](../ai/PRESET_CONTRACT_V1.md)                        | `id`、`version`                                  | Preset自体の識別と版であり、モデルの識別ではないため、一致を求めません                                                                                                                    |

すべてのmanifestを`--manifest`で受け付ける案は、1対1に対応しない項目を比べて誤検出するため退けました。

## 兄弟repoの対応表

| Project | 仕様書                                                                                                                                                            | 例・validator                                                                                                                                            | game固有manifestとの関係                          |
| ------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------ | ------------------------------------------- |
| Shougi  | [`AI_MODEL_METADATA.md`](AI_MODEL_METADATA.md)                                                                                                                 | [`family_metadata.json`](../../models/examples/family_metadata.json)、[`validate_metadata.py`](../../tools/family_metadata/script/validate_metadata.py) | runtime/package manifestとは独立                |
| Othello | [`family-model-metadata.md`](https://github.com/tomiya7688/Kadoka-othello-AI/blob/main/doc/family-model-metadata.md)                                           | packageの`metadata.json`、共通validator                                                                                                                    | `manifest.json`からmetadataを参照。binary形式はゲーム固有 |
| Tetris  | [`AIモデルメタデータ.md`](https://github.com/tomiya7688/kadoka_tetris_ai/blob/main/docs/AI%E3%83%A2%E3%83%87%E3%83%AB%E3%83%A1%E3%82%BF%E3%83%87%E3%83%BC%E3%82%BF.md) | [`family_metadata.json`](https://github.com/tomiya7688/kadoka_tetris_ai/blob/main/models/examples/family_metadata.json)、共通validator                    | Python設定と将来のC++ runtime形式から独立               |

3 repoの仕様とvalidatorを照合し、必須項目、format identifier、対応game値が一致することを確認しています（前回の照合の記録です。2026-12-24 の作業では、Othello と Tetris の repo に GitHub からアクセスできず、再照合していません）。Othello validatorは加えてbenchmark数値の有限性を検査します。

## 検証例

将棋の例は[`family_metadata.json`](../../models/examples/family_metadata.json)です。CIのmetadata validatorで`game=shogi`を指定して検査します。

## 英語版

[AI Model Metadata](AI_MODEL_METADATA.md)
