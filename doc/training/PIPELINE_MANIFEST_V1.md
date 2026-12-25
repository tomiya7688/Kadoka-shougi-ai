# Pipeline Manifest v1

- 目的: パイプラインの部品・設定・データ・seedを保存し、工程を固定順に再実行できるようにする形式を定めます。
- 状態: v1 仕様（基盤部分のみ実装済み。各工程の実装は未実装）
- 最終確認日: 2026-12-25

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

Parser→Preprocess→Split→Trainer→Selector の5工程を、部品の参照・設定ハッシュ・データセットの参照・seedとしてマニフェストに保存します。マニフェストから読み直し、工程を固定順に1つずつ実行して、実行記録を比べられます。

v1 の主な内容は次のとおりです。

- 形式は UTF-8 の JSON です。キーの順序は固定し、同じ内容からは同じ文字列を作ります。
- 工程は5つすべてを、固定順（parser, preprocess, split, trainer, selector）で1回ずつ含みます。
- 各工程の実装は差し込み式です。本モジュールは工程の具体的な処理を持ちません。
- 実行記録は、工程ごとの入力と出力のダイジェストを連鎖させ、同じマニフェストなら同じ記録になります。

## 対象の範囲

- 実装場所: `tools/pipeline_manifest/`（ヘッダは `kadoka/pipeline/pipeline_manifest.hpp`）。
- テスト: `tests/pipeline_manifest_test.cpp`（CTest 名 `pipeline_manifest_test`）。
- 関連: [公式学習レシピ v1](TRAINING_RECIPE_V1.md)、[PRESET_CONTRACT_V1](../ai/PRESET_CONTRACT_V1.md)。

## マニフェストの形

```json
{"schema_version":1,"seed":42,"steps":[{"step":"parser","component_id":"...","version":"1","config_hash":"fnv1a64:0123456789abcdef"}, ...],"dataset_refs":[{"dataset_id":"selfplay-2026-01","dataset_revision":"sha256:..."}]}
```

- `schema_version`: 必ず `1` です。それ以外は拒否します。
- `seed`: 0 から 2^64-1 までの符号なし整数です。
- `steps`: 5工程を固定順に並べた配列です。各要素は `step`、`component_id`、`version`、`config_hash` を持ち、すべて空であってはなりません。
- `config_hash`: `fnv1a64:` に続く16桁の小文字の16進です（仮の値（#67））。
- `dataset_refs`: 空でない配列です。`dataset_id` は重複してはならず、`dataset_revision` は空であってはなりません。

## 検証と読み書き

- `validate_manifest` が、版・工程の過不足と順序・設定ハッシュの形式・データ参照を検査します。
- `parse_manifest` は、未知のキー、型違い、負の seed、構文誤りを拒否します。
- `save_manifest` と `load_manifest` が、ファイルへの保存と読み込みを行います。読み込み時も同じ検査を通ります。

## 再実行の手順（sequential runner）

`run_sequential` は次の順に動きます。

1. マニフェストを検査し、JSON 文字列のダイジェストを作ります（`manifest_digest`）。
2. 工程を固定順に1つずつ取り出し、同じ工程名のハンドラを呼びます。
3. ハンドラには、部品の識別子・設定ハッシュ・seed・直前の出力ダイジェストを渡します。最初の工程の入力は `manifest_digest` です。
4. ハンドラの出力ダイジェストを記録し、次の工程の入力にします。空の出力は拒否します。
5. 工程ごとの記録と最終ダイジェスト（`final_digest`）を返します。`run_record_to_json` で決定的な JSON にできます。

ハンドラが未登録の工程があれば、実行前に拒否します。

## 設計判断

- 工程の実装を本モジュールに含めません。各工程の実装は、それぞれの Issue で作り、ハンドラとして差し込みます。
- 設定ハッシュは、SHA-256 ではなく FNV-1a 64 bit を使います（仮の値（#67））。偶発的な変更の検出のみが目的です。SHA-256 への置換は後続で行い、形式の接頭辞で区別します。
- 工程の順序は固定します。順序を変える場合は schema_version を上げます。

## 未実装

- 各工程の実際の実装（Parser・Preprocess・Split・Trainer・Selector）と、それらの部品参照への接続は未実装（依存: #11 #41 #42 #43 #44）です。
- SHA-256 による設定ハッシュは未実装です（仮の値（#67））。
- 既存の `tools/user_model_e2e/src/pipeline.cpp` の固定手順を、マニフェストから再実行する形へ移す作業は未実装（依存: #11 #41 #42 #43 #44）です。

## テスト

`pipeline_manifest_test` が次を検証します。

- マニフェストの直列化・読み直し・再直列化が同じバイト列になること。
- ファイルへの保存と読み込みが往復すること。
- 版違い、工程の欠落、順序違い、設定ハッシュの形式違い、空のデータ参照、未知のキー、負の seed が拒否されること。
- 工程が固定順に1回ずつ実行され、入力が直前の出力と一致すること。
- 同じマニフェストの再実行、読み直したマニフェストの再実行で、実行記録が一致すること。seed が変わると最終ダイジェストが変わること。
- 未登録の工程があると拒否されること。
