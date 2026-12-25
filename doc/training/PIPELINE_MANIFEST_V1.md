# Pipeline Manifest v1

- 状態: v1 仕様（部品の検査と順次実行まで。学習を伴う段階は未実装）
- 最終確認日: 2026-12-25

## 要約

Parser、Preprocess、Split、Trainer、Selector の5段階を、部品・設定・設定hash・データ参照・seed とともに manifest JSON として保存します。同じ manifest から段階を順に実行すると、同じ記録（段階ごとの出力と全体digest）になることを確認できます。段階の中身は関数として差し込むため、未実装の具体的な段階に依存しません。

## 目的と範囲

学習パイプラインの構成を後から再現できるようにするため、構成を1つのファイルに残し、再実行の結果を比べられるようにします。

対象は次のとおりです。

- 段階の固定順（`kStepOrder`）と、manifest の保存・読込・検査
- 設定 hash（`compute_config_hash` の結果）の再計算による改ざん検出
- 段階の実装を順に呼ぶ `run_pipeline` と、実行記録の digest

対象外は次のとおりです。

- Parser・Preprocess・Split・Trainer・Selector の具体的な処理（学習基盤と対局評価に依存するため未実装）
- 学習によるクラスタリングや閾値の実測（学習基盤と対局評価に依存するため未実装）
- 段階の出力の保存先やチェックポイントの管理（既存の Checkpoint Manager の範囲）

## 構成

- `tools/pipeline_manifest/include/kadoka/pipeline/pipeline_manifest.hpp`: manifest の型、`validate_manifest`、JSON の変換・保存・読込
- `tools/pipeline_manifest/include/kadoka/pipeline/pipeline_runner.hpp`: `StepFunction`、`run_pipeline`、実行記録
- テスト: `tests/pipeline_manifest_test.cpp`（CTest 名 `pipeline_manifest_test`）

## manifest の形式

- `schema_version`: 現在は `1`。一致しない版は読み込みで拒否します。
- `pipeline_id`: 空不可。
- `seed`: 全段階へ渡す乱数の初期値。
- `steps`: `parser`、`preprocess`、`split`、`trainer`、`selector` の順に、ちょうど1つずつ並べます。各段階は `component_id`、`version`、`config`、`config_hash` を持ちます。
- `datasets`: 名前と参照先の組。名前は manifest 内で一意です。

`config_hash` は保存時に再計算し、読込時に一致を検査します。設定を書き換えると読込が失敗します。

## 順次実行と再現性

`run_pipeline` は次の手順で実行します。

1. `validate_manifest` で manifest を検査します。
2. 実装の段階名が `kStepOrder` と過不足なく一致するか検査します。
3. `kStepOrder` 順に各段階の実装を呼び、先行段階の出力を `upstream` として渡します。
4. 空の出力は不正として拒否します。
5. 段階の `config_hash` と出力から `run_digest` を計算して返します。

同じ manifest と同じ実装からは、同じ `run_digest` が得られます。テストは、保存した manifest を読み直して実行しても同じ記録になることを確かめます。

## 段階の接続規則

未実装の具体段階（Parser・Preprocess・Split・Trainer・Selector）は、`StepFunction` を `run_pipeline` へ差し込む形で接続します。接続の規則は次のとおりです。

- 入力: 各段階は `StepInput` を受け取ります。`seed` は manifest の値を全段階で共通に使います。`upstream` は `kStepOrder` で先行する段階の出力だけを、段階名をキーにして渡します。先頭の `parser` は空の `upstream` を受け取ります。
- 後続の段階は、直前の段階だけでなく先行する全段階の出力を参照できます。どの段階の出力を使うかは、各段階の実装が決めます。
- 出力: 文字列で返します。空の出力は拒否されます。出力の形式（学習済みモデル、分割結果など）は、各段階の実装を作る Issue（#11 #41 #42 #43 #44）で決めます。この Issue では形式を固定しません。
- 実装の過不足: 5段階のすべてに実装が必要で、`kStepOrder` に無い名前の実装は拒否されます。
- 記録: 段階ごとに `component_id`・`config_hash`・出力を残します。全体の `run_digest` は、段階名と `config_hash` の組をキーにして出力を `compute_config_hash` で hash した値です。

## 既定値と退けた案

- 段階の順序は固定にしました。任意の順序や段階の追加・省略は、設計の変更として扱います。
- 版は `1` から始めました。版の不一致は拒否し、暗黙の互換読込はしません。
- 段階の実装は `std::function` で差し込みます。Parser などを先に実装しなくても、部品の受け口と再現性の検査を先に確定できるためです。退けた案は、段階を継承したクラス階層です。差し替えが重く、テストの組み立ても難しくなるため採用しませんでした。
- 全体digestは既存の `compute_config_hash`（sha256）で計算し、新しいhash関数は追加しませんでした。
- 段階の出力は文字列としました。出力の型（学習済みモデルなど）は、段階の実装が文字列へ直列化して渡します。

## 検証と例外

- 不正な版、段階の欠落・順序違い、空の部品識別子・版、`config_hash` の不一致、データ参照の重複は `std::invalid_argument` です。
- 読込の入出力失敗は `std::runtime_error` です。
- 同じ manifest を2回実行した結果が一致することを、テストで確かめます。

## 未実装（依存先）

- 各段階の具体的な実装（Parser、Preprocess、Split、Trainer、Selector）: 学習基盤と対局評価に依存するため、`run_pipeline` へ関数として差し込む形で後から実装します。
- 学習によるクラスタリングや閾値の実測: 学習基盤と対局評価に依存するため未実装です。
- CLI からの実行: 段階の実装が揃った後に追加します。

## 関連文書

- [Dataset Splitter v1](DATASET_SPLITTER_V1.md): Split 段階の分割規則の候補
- [Trainer v1](TRAINER_V1.md): Trainer 段階の出力の候補
- [Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md): 段階の出力の参照管理
