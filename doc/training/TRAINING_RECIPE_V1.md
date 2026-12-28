# 公式学習レシピ v1

- 目的: 1つの公式モデル世代の作成に使った入力と設定を記録する、v1 マニフェストの形式を定めます。
- 状態: 現行（v1）
- 最終確認日: 2026-12-28

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

このマニフェストは、1つの公式モデル世代を作るために使った入力と設定を記録します。再現性のための記録であり、学習の実行、データセットの解決、チャンピオンの選択は行いません。

v1 の主な内容は次のとおりです。

- 形式は UTF-8 の JSON です。
- データセットは、リビジョンを固定した内容ダイジェストまたは不変のレジストリスナップショット ID で指定します。
- 読み取り側と書き込み側は、不正な UTF-8 を拒否します。
- 検証は、呼び出し側が渡すレジストリのデータに対して行います。データセットのパスは開かず、参照を黙って書き換えることもしません。
- 直列化は決定的です。プロパティの順序、数値の表記、文字列のエスケープを固定しています。

## JSON の形

v1 の文書は、次のフィールドを持つ UTF-8 の JSON です。

```json
{
  "schema_version": 1,
  "datasets": [
    { "dataset_id": "selfplay-2026-01", "dataset_revision": "sha256:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "weight": 1.0 }
  ],
  "source_weights": {
    "external": 0.0,
    "human": 0.0,
    "league": 0.0,
    "self": 1.0
  },
  "architecture_id": "policy-value-v1",
  "architecture_version": "1",
  "effective_config": {
    "batch_size": 32,
    "learning_rate": 0.01,
    "optimizer": "adam"
  },
  "config_hash": "sha256:2212b4020bc7b36774309460140f000ce55fc9b7b004c1e968185579c9b355c6",
  "champion_generation": 1,
  "autotune_config_id": null,
  "evaluation_result_id": null
}
```

各フィールドの意味は次のとおりです。

- `schema_version`: 必ず `1` とします。未対応のバージョンは読み取り側が拒否します。
- `datasets`: 空でない配列です。各要素は `dataset_id`、不変で空でない `dataset_revision`、有限で正の `weight` を持ちます。リビジョンは内容ダイジェストまたは不変のレジストリスナップショット ID で、付け替えてはいけません。
- `source_weights`: `self`、`external`、`league`、`human` の設定上の比率を記録します。4つのキーすべてが必要です。
- `architecture_id` と `architecture_version`: モデルのアーキテクチャを識別します。
- `effective_config`: マニフェストに保存される、正規化された有効なアーキテクチャと学習の設定オブジェクトです。世代を再現するために必要な値を含みます。
- `config_hash`: 正規化された `effective_config` の UTF-8 バイト列に対する SHA-256 の小文字の16進表記を、`sha256:` の後ろに付けた値です。ダイジェストは生成側が計算します。このライブラリはその表記を検証し、両方の値を保持するため、利用側が検証できます。
- `champion_generation`: 範囲 `0` から `18446744073709551615` までの符号なし 64 ビット整数です。小数、指数表記、負の値、この上限を超える値は拒否されます。
- `autotune_config_id` と `evaluation_result_id`: null を許す参照です。値がある場合は、この世代で使った正確な設定と結果を指します。

## 検証

レシピは、次の条件をすべて満たす場合にのみ有効です。

- 必須の文字列と参照が空でないこと。
- データセット ID が一意であり、すべての `(dataset_id, dataset_revision)` の組が、渡された Dataset Registry の参照先に存在すること。
- 各リビジョンが固定されており、各データセットの weight が有限かつ 0 より大きいこと。
- `effective_config` が正規化された JSON オブジェクトであること。
- JSON のオブジェクトと配列のネストが、ルートのオブジェクトを含めて 64 個以下であること。これより深い入力は拒否されます。
- `config_hash` が `sha256:` の接頭辞を持ち、正確に 64 文字の小文字の16進数字であること。ダイジェストは生成側が計算します。利用側は保存された設定から検証できます。
- 各 source weight が有限で `[0, 1]` の範囲にあり、4つの source weight の合計が `1e-9` の誤差内で 1 になること。
- `champion_generation` が、文書に定められた範囲の符号なし 64 ビット整数であること。小数、指数表記、負の値、オーバーフローは拒否されます。
- スキーマのバージョンが対応しているものであること。

ID の重複、未知の参照、不正な weight、不正な形式の JSON、未対応のバージョンは、すべてエラーです。

## 決定的な直列化

v1 の書き込み側は、コンパクトな UTF-8 の JSON を出力します。BOM、不要な空白、末尾の改行はありません。プロパティの順序は次のとおりに固定します。

- トップレベル: `schema_version`、`datasets`、`source_weights`、`architecture_id`、`architecture_version`、`effective_config`、`config_hash`、`champion_generation`、`autotune_config_id`、`evaluation_result_id`。
- datasets: 要素は `dataset_id` の UTF-8 バイト列の昇順に並べます。
- データセットの要素: `dataset_id`、`dataset_revision`、`weight`。
- source weights: `external`、`human`、`league`、`self`。
- `effective_config` 内のオブジェクトのプロパティ: UTF-8 バイト列の昇順に並べます。配列の要素は入力された順序を保持します。

文字列は UTF-8 です。書き込み側は、引用符を `\"`、バックスラッシュを `\`、制御文字のバックスペース、フォームフィード、改行、復帰、タブをそれぞれ `\b`、`\f`、`\n`、`\r`、`\t` でエスケープします。その他の制御バイトは小文字の `\u00hh` で表します。スラッシュと非 ASCII の UTF-8 バイトはエスケープしません。null は `null`、真偽値は小文字で表します。データセットの weight と source weights は、ロケールに依存しない、往復して同じ値に戻せる最短の10進表記を使います。整数フィールドは、符号・小数・指数のない符号なし10進数で表します。

`effective_config` 自体も、コンパクトな JSON、キーのソート、上記の文字列エスケープを使う必要があります。数値トークンの表記は、正確な設定のバイト列の一部として保持されます。直列化は、メモリ上の正規化されていない設定文字列を拒否します。`config_hash` は、これらの正規化された UTF-8 バイト列に対する SHA-256 です。

再現用の `config_hash` は `compute_config_hash` で計算できます。この関数は `effective_config` を先に正規化してから SHA-256 を求めるため、空白やキーの順序だけが違う同じ設定は同じ値になります。検証は表記だけを確認し、保存された値と設定の一致は確認しません。一致の確認は、呼び出し側が `verify_config_hash` を呼んで行います。既定値と退けた案は [公式学習レシピの再現用hashの既定値](../ai/TRAINING_RECIPE_REPRODUCTION_HASH_V1.md) に記録します。

マニフェストには、source weights とデータセットごとの倍率を設定どおりに保存します。学習のコードがそれらをどう適用するかを決めます。直列化の処理では、正規化などによる変更は行いません。

## 完了条件の対応状況（#14）

recipe schema、validation、serialization、試験、本ページ（doc/training）は実装済みです。ソースは `tools/training_recipe/`、試験は `tests/training_recipe_test.cpp` です。

## 参照と世代と hash の照合

通常の検証と読み込みは、マニフェスト単体で確認できる条件だけを検査します。外部の記録との照合は、次の関数を呼び出し側が明示的に呼びます。

| 関数                                    | 照合の内容                                                                                   |
| ------------------------------------- | --------------------------------------------------------------------------------------- |
| `validate_training_recipe_references` | `autotune_config_id` と `evaluation_result_id` が、渡された既知の ID の集合にあることを確認します。null は照合しません。 |
| `validate_generation_successor`       | 次の世代が直前の世代より大きいことを確認します。同じ世代と小さい世代は拒否します。                                               |
| `verify_config_hash`                  | 保存された `config_hash` が、`effective_config` から再計算した値と一致することを確認します。                         |

仕様の選択と退けた案は次のとおりです。

- 既知の ID は呼び出し側が集合で渡します。ライブラリが評価や調整の保存先を直接読む案は、保存形式に依存し、マニフェスト単体で検証できなくなるため退けました。
- 世代は厳密な増加とします。同じ世代の再保存を許す案は、1つの世代に複数の記録ができ、どれが正しいかを決められないため退けました。世代の欠番は許します。連番を必須にする案は、不採用の候補で番号が進む運用を妨げるため退けました。

## 未接続の接続部分

次の接続は、相手側の実装で扱います。

| 接続                                                  | 現在の扱い                    | 依存        |
| --------------------------------------------------- | ------------------------ | --------- |
| 世代生成の実行がマニフェストを作成して保存し、直前の世代と `config_hash` を照合する処理 | 照合の関数だけがあります。呼び出しは未接続です。 | Issue #69 |
| 既知の Auto Tuning 設定 ID の供給                           | 未接続です。                   | Issue #51 |
| 既知の評価結果 ID の供給                                      | 未接続です。                   | Issue #50 |

データセット参照は、呼び出し側が `DatasetRegistryReference` の一覧を渡して照合します。このライブラリはレジストリの保存先を直接読みません。一覧を渡さない読み込みは、参照の実在を確認しません。

## 試験

`tests/training_recipe_test.cpp`（CTest名 `training_recipe_test`）で、次を確認します。

- weight の検証（0、負、非有限、合計の不一致）
- 往復変換と、データセットの入力順に依存しない直列化
- ID の重複と、未知のデータセット参照の拒否
- 再現用hashの既知の値、キー順と空白への非依存、保存したマニフェストからの再計算
- 参照 ID の照合、世代の増加、保存された hash の一致
