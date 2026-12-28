# 学習テンプレートRegistry

- 目的: 学習方式（教師あり・Policy-Value・TD）を宣言的な学習テンプレートとして登録、参照、列挙するRegistryの仕様を示します。
- 状態: 実装済みの最小版です。メモリ内のコアと、JSONによる往復保存を含みます。学習処理本体は対象外です。
- 最終確認日: 2026-12-28

## 要約

学習テンプレートRegistryは、学習方式の宣言を `識別子 + 版番号` の組で保持します。テンプレートには、学習方式、ハイパーパラメータの範囲と既定値、必要なdatasetの役割、checkpointに必須の項目、ハードウェアの推奨と要件、互換情報を書きます。

Registryは次の性質を持ちます。

- 登録時に全項目を検証し、不正な値・未知の項目・重複を拒否します。
- 登録したテンプレートは変更できません。変更には新しい版番号での登録が必要です。
- 参照は登録済みの内容のコピーを返します。
- 永続化は `kadoka.training_template_registry` schema版1のJSONで行い、往復で同じ内容に戻ります。未知のschema名とschema版は構造化エラーで拒否します。
- コアはメモリ内だけで動き、ファイルシステムには触れません。

学習処理（損失・勾配の計算、ネットワーク、学習ループ）は含みません。テンプレートは「どの学習をどの条件で行うか」を宣言するだけです。

## 目的と非対象

| 区分  | 内容                                         |
| --- | ------------------------------------------ |
| 目的  | 学習方式の宣言を登録、検証、列挙、保存できる形で管理する               |
| 非対象 | 各高度trainerの本体、学習の実行、ファイル保存、checkpointの読み書き |

## 用語

| 用語                 | 意味                                                                                                                            |
| ------------------ | ----------------------------------------------------------------------------------------------------------------------------- |
| テンプレート             | 学習方式の宣言。版番号を持つ不変のエントリです                                                                                                       |
| 識別子（template_id）   | テンプレートを表す小文字の名前です。例: `supervised_policy`                                                                                      |
| 版（version）         | 1以上の整数です。同じ識別子の中で変更のたびに増やします                                                                                                  |
| 学習方式（trainer_type） | `supervised`・`policy_value`・`temporal_difference` のいずれかです                                                                     |
| 既定の設定              | 各ハイパーパラメータの既定値です。範囲の `default_value` として持ちます                                                                                  |
| 役割（dataset role）   | 学習に必要なdatasetの用途名です。`training`・`validation`・`benchmark`・`league_eval` のいずれかで、DatasetRoleの名前と一致させます。例: `training`、`validation` |

## テンプレートの構成

| 項目                           | 型      | 規則                                                                         |
| ---------------------------- | ------ | -------------------------------------------------------------------------- |
| `template_id`                | 文字列    | 小文字英字で始まり、英小文字・数字・`_`・`-` のみ。64文字以内                                        |
| `version`                    | 整数     | 1以上1000000以下                                                               |
| `display_name`               | 文字列    | 整形されたUTF-8。空白のみ・制御文字は不可。128バイト以内                                           |
| `trainer_type`               | 列挙     | 3種類のいずれか                                                                   |
| `hyperparameters`            | 配列     | 件数は64以下。各要素の規則は次の表                                                         |
| `required_dataset_roles`     | 文字列配列  | 1件以上16件以下。重複不可。DatasetRoleの名前（training・validation・benchmark・league_eval）のみ |
| `required_checkpoint_fields` | 文字列配列  | 1件以上64件以下。識別子形式で重複不可                                                       |
| `hardware`                   | オブジェクト | 次の表                                                                        |
| `compatibility`              | オブジェクト | 次の表                                                                        |

### ハイパーパラメータの規則

| 項目                                  | 規則                               |
| ----------------------------------- | -------------------------------- |
| `name`                              | 識別子形式。同じテンプレート内で重複不可             |
| `minimum`・`maximum`・`default_value` | 有限の数値のみ。`minimum` は `maximum` 以下 |
| `default_value`                     | `minimum` 以上 `maximum` 以下        |
| `integer`                           | `true` のとき、3つの値はすべて整数である必要があります  |

### ハードウェアと互換情報の規則

| 項目                                              | 規則                                        |
| ----------------------------------------------- | ----------------------------------------- |
| `gpu_required`                                  | `true` のとき `gpu_preferred` も `true` が必要です |
| `gpu_preferred`                                 | GPUの優先使用を示します                             |
| `min_memory_mb`                                 | 1048576以下。0は指定なしを表します                     |
| `preferred_precision`                           | `fp32`・`bf16`・`fp16` のいずれかです              |
| `architecture_id`                               | 識別子と同じ形式です（`-` を許します）                     |
| `min_checkpoint_schema`・`max_checkpoint_schema` | 1以上1000以下です。最小は最大以下が必要です                  |
| `input_feature_sets`                            | 1件以上32件以下。識別子形式で重複不可です                    |

## 検証と登録

検証は `validate_training_template` が全問題を配列で返します。登録は `register_template` が検証を行い、最初の問題を構造化例外として送出します。

登録の手順は次のとおりです。

1. テンプレート全体を検証します。問題があれば例外を送出し、registryは変更しません。
2. 同じ識別子と版の組が登録済みなら `DuplicateTemplateVersion` で拒否します。既存の内容は変わりません。
3. 問題がなければ、識別子ごとの版番号表へ追加します。

## 参照と列挙

| 操作                   | 結果                                |
| -------------------- | --------------------------------- |
| `find(id, version)`  | 登録済みテンプレートのコピー、または未登録なら `nullopt` |
| `latest_version(id)` | 最大の版番号、または未登録なら `nullopt`         |
| `list_versions(id)`  | 版番号の昇順一覧。未登録なら空                   |
| `list_templates()`   | 識別子の辞書順、同じ識別子では版の昇順に並んだ要約         |
| `size()`             | 版を区別した登録総数                        |

テンプレートを更新・削除する操作はありません。registryの内容は登録の追加だけで変わります。

## 永続化

永続化はJSONの1行で、次の形になります。

```json
{"schema":"kadoka.training_template_registry","schema_version":1,"templates":[...]}
```

- `schema` は `kadoka.training_template_registry` と完全一致する必要があります。違う場合は `UnsupportedSchemaName` を送出します。
- `schema_version` は1だけを受け付けます。それ以外は `UnsupportedSchemaVersion` を送出します。
- `templates` は登録と同じ規則で1件ずつ復元します。項目パスは `templates[i]` から始まります。
- 最上位と各テンプレートの未知の項目は拒否します（`UnknownField`）。
- JSONの重複キーは拒否します（`DuplicateEntry`）。入れ子は32段までです。
- 数値は最短の往復可能な表記で書きます。そのため復元後の再シリアライズは元の文字列と一致します。

## エラー種別

| 種別                         | 意味                  |
| -------------------------- | ------------------- |
| `InvalidField`             | 形式が不正、または必須項目がありません |
| `OutOfRange`               | 値が範囲外です             |
| `UnknownField`             | 許可されていない項目があります     |
| `DuplicateEntry`           | 同じ名前やキーが重複しています     |
| `DuplicateTemplateVersion` | 同じ識別子と版が登録済みです      |
| `NotFound`                 | 内部の整合性が崩れたときに使います   |
| `TypeMismatch`             | JSONの型が期待と違います      |
| `MalformedJson`            | JSONの構文が不正です        |
| `UnsupportedSchemaName`    | schema名が未知です        |
| `UnsupportedSchemaVersion` | schema版が未対応です       |

例外は `TrainingTemplateRegistryError` で、種別（`code()`）と項目パス（`field()`）を持ちます。

## 参照テンプレート

同梱の参照テンプレートは3件です。いずれも版1で、学習方式ごとの代表的な宣言です。

| 識別子                     | 学習方式                  | 役割                      | 特徴                                                                     |
| ----------------------- | --------------------- | ----------------------- | ---------------------------------------------------------------------- |
| `supervised_policy`     | `supervised`          | `training`、`validation` | 学習率・バッチ・エポック・重み減衰を持ちます                                                 |
| `policy_value_baseline` | `policy_value`        | `training`、`validation` | 価値損失の重みを持ち、リプレイ位置をcheckpointに含みます。自己対局データは生成元（source_type）で表し、役割にはしません |
| `td_value_baseline`     | `temporal_difference` | `training`、`benchmark`  | 割引率と減衰係数を持ち、GPUは任意です                                                   |

これらは宣言であり、学習結果の性能や収束を保証しません。

## 学習ジョブの実行器（run_heavy_slot）

学習ジョブを同時に1件だけ、1コアに固定して実行し、学習率の探索結果を残す実行器です。入口は `tools/heavy_job/run_heavy_slot.sh <job.json>` で、本体は `tools/heavy_job/heavy_slot.py` です。

### job.json

```json
{"command": ["python3", "train.py", "--lr", "{lr}", "--seed", "{seed}"], "results_dir": "out/run1", "seed": 7}
```

- command の引数の `{lr}` は学習率、`{seed}` は seed に置き換えます。`{lr}` が無い command は設定不備（終了コード 2）です。
- 環境変数 `KADOKA_LEARNING_RATE` と `KADOKA_SEED` も子プロセスへ渡します。
- 学習コマンドは、標準出力の最終行に `{"val_loss": 数値}` の JSON を出す必要があります。読めない時は失敗（終了コード 3）です。

### 同時実行と1コア固定

- flock のロックファイルを非待機で取ります。既定の場所は `${TMPDIR:-/tmp}/kadoka_heavy_slot.lock` で、`KADOKA_HEAVY_SLOT_LOCK` で変更できます。
- 取れない時は何も実行せず、終了コード 75 で終わります。`result.json` は書きません。
- 学習コマンドは `taskset -c 0` で core 0 に固定します。

### 学習率の探索

- 学習率の既定値は持ちません。
- 対数スケールの範囲 [1e-5, 1e-1]（log10 で -5 から -1）を、等間隔の 9 点（0.5 刻み）で測ります。
- 検証損失が最小の点の両隣を区間にし、黄金分割で 12 回縮めます。
- 試行は合計 23 回です（格子 9 + 黄金分割の初期 2 + 反復 12）。同じ値の時は先に実行した点を選びます。
- 試行が1件でも非0で終了した時点で探索を打ち切ります。

### result.json

| キー                  | 内容                                                                   |
| ------------------- | -------------------------------------------------------------------- |
| exit_code           | 0 は成功。失敗時は失敗した試行の終了コード                                               |
| started_utc / finished_utc | 開始と終了の時刻（UTC、ISO 8601）                                                |
| stdout_tail         | 成功時は選んだ試行、失敗時は失敗した試行の標準出力の末尾 200 行                                   |
| command             | job.json の command（テンプレートのまま）                                        |
| seed                | job.json の seed                                                      |
| learning_rate       | 選んだ学習率（失敗時は null）                                                    |
| validation_loss     | 選んだ検証損失（失敗時は null）                                                   |
| search_history      | 試行の列。各要素は log10_lr、learning_rate、exit_code、validation_loss を持つ          |
| error               | 失敗の理由（成功時は null）                                                     |

### 終了コード

| 値      | 意味                                                                 |
| ------ | ------------------------------------------------------------------ |
| 0      | 成功                                                                 |
| 2      | 設定不備（job.json が不正、`{lr}` が無い、result.json を書けない、引数が不正）                |
| 3      | 学習出力の最終行が読めない                                                      |
| 75     | ロックを取れない（別の学習ジョブが実行中）。何も実行せず、result.json も書かない                    |
| 127    | 学習コマンドを起動できない                                                      |
| その他  | 学習コマンドの終了コード（シグナルで終わった時は 128 + シグナル番号）                              |

### 試験

- `tests/heavy_slot_test.py` を CTest の `heavy_slot_test` として登録します。成功・失敗・ロック競合の 3 件を、`python3 -c` の数行の合成データで検査します。大きな学習は実行しません。

### 非対象

- 学習の中身（モデル、損失、データ）は対象外です。学習コマンドが検証損失を出すことだけを前提にします。
- 複数ジョブの並列実行は対象外です（1件ずつ実行します）。

## 関連ファイル

| 種類      | パス                                                                             |
| ------- | ------------------------------------------------------------------------------ |
| ヘッダー    | `tools/training_recipe/include/kadoka/training/training_template_registry.hpp` |
| 実装      | `tools/training_recipe/src/training_template_registry.cpp`（登録簿と参照テンプレート）       |
| 実装      | `tools/training_recipe/src/training_template_validation.cpp`（検証）               |
| 実装      | `tools/training_recipe/src/training_template_json.cpp`（JSON の解析と直列化）           |
| 内部ヘッダー  | `tools/training_recipe/src/training_template_internal.hpp`（翻訳単位間の共有）           |
| テスト     | `tests/training_template_registry_test.cpp`                                    |
| 既存の類似仕様 | `tools/training_recipe`（学習recipeの検証と正規化）                                       |
| 実行器    | `tools/heavy_job/run_heavy_slot.sh`（ロックと入口）                                    |
| 実行器    | `tools/heavy_job/heavy_slot.py`（学習率の探索と result.json）                          |
| 試験      | `tests/heavy_slot_test.py`（CTest `heavy_slot_test`）                                |

既存の学習recipeは `architecture_id` と有効設定JSONを扱います。本Registryのテンプレートは、その前段として「どの学習方式を、どの範囲で行えるか」を宣言します。

## 検証

- テストは `g++ -std=c++20 -Wall -Wextra -Werror` で、ライブラリとテストの2ファイルだけを結合してビルドします。
- テストは108件の検査を行い、正常系・異常系・往復・版管理・JSONの異常を確認します。
- CMakeへの組み込み（ライブラリとテストの登録）は済んでいます。本仕様は実装の規則を定めます。

## 未解決事項

- CMakeLists.txt へのライブラリとテストの登録は済んでいます。
- テンプレートから実際の学習器を生成する仕組みは対象外です。
- 参照テンプレートの既定値・範囲・ハードウェアの値は仮の値です。学習本体が無いため測定できず、未決です（#66）。
  学習率の既定値 `1e-3` は宣言上の値で、run_heavy_slot は既定値を使わず [1e-5, 1e-1] を探索します。両者の整合は学習本体の Issue で決めます（依存先は未確認、関連は #10）。
