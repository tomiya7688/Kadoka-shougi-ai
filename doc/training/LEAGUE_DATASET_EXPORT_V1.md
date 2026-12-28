# League Dataset Export v1

- 目的: usi_match が出した games.jsonl から、学習に使う対局データのファイルと、その出自を記録するマニフェストを作る CLI の仕様を定義します。
- 状態: 現行（v1）
- 最終確認日: 2026-12-17
- 関連: [Dataset Registry v1](DATASET_REGISTRY_V1.md)、[Dataset Splitter v1](DATASET_SPLITTER_V1.md)

## 要約

`tools/league_dataset/export_games.py` は、1個以上の games.jsonl を読み、`moves` を持つ対局だけを `<dataset_id>.games.jsonl` に書き出します。同時に `<dataset_id>.manifest.json` を作り、生成元（自己対局）、用途、利用条件、入力ファイルの SHA-256、局数、除外数を記録します。Dataset の中身を Registry へ登録する処理は含みません。

## 目的と範囲

- 解決する問題: usi_match の出力を学習に使う前に、対象の局だけを取り出し、どの入力から作られたかを後から追えるようにします。
- 対象: games.jsonl の読み込み、対象行の判定、対局データとマニフェストの書き出し、CLI 引数の検査。
- 対象外: Dataset Registry への登録（後続の作業）、parent_dataset_id による派生、リアルタイムの書き出し、学習器への入力変換。

## 入力

入力は games.jsonl です。1行が1局の JSON オブジェクトで、次のキーを使います。

| キー              | 用途                     |
| --------------- | ---------------------- |
| `moves`         | 開始局面からの全手（配列）          |
| `result`        | 対局結果                   |
| `reason`        | 終局理由                   |
| `plies`         | 手数（`moves` の長さと一致すること） |
| `opening_moves` | 定跡手。出力には含めません。         |

## 対象行の判定

次のどちらかに当たる行は対象外として `skipped_count` に数えます。

- `moves` がない、または配列でない（古い形式の行）。
- `plies` が整数でない、または `moves` の長さと一致しない。

空行は数えません。JSON として読めない行、またはオブジェクトでない行は、データを黙って失わないようにエラーにします。

## CLI

```text
python3 tools/league_dataset/export_games.py <games.jsonl>... \
  --out-dir <出力先> --dataset-id <ID> --license <利用条件> --role <用途> \
  [--generator-id <ID> --generator-version <版>] \
  [--opponent-id <ID> --opponent-version <版>]
```

| 引数                                       | 必須       | 内容                                                         |
| ---------------------------------------- | -------- | ---------------------------------------------------------- |
| 位置引数                                     | 必須（1個以上） | 入力の games.jsonl のパス                                        |
| `--out-dir`                              | 必須       | 出力先。無ければ作成します。                                             |
| `--dataset-id`                           | 必須       | 小文字英数字・`_`・`-` のみ、1〜128文字。Windows の予約デバイス名（`con` など）は不可です。 |
| `--license`                              | 必須       | 利用条件。空文字は不可です。既定値は作りません。                                   |
| `--role`                                 | 必須       | `training`、`validation`、`benchmark`、`league_eval` のいずれか。   |
| `--generator-id` / `--generator-version` | 任意       | 対で指定します。                                                   |
| `--opponent-id` / `--opponent-version`   | 任意       | 対で指定します。                                                   |

## 出力

### `<dataset_id>.games.jsonl`

1局1行です。キーは `moves`、`result`、`reason`、`plies` のみで、この順に出力します。入力に無いキーは `null` にします。

### `<dataset_id>.manifest.json`

| 項目                                               | 内容                                                                                                                      |
| ------------------------------------------------ | ----------------------------------------------------------------------------------------------------------------------- |
| `dataset_id`                                     | 指定された ID                                                                                                                |
| `source_type`                                    | 常に `self_play`                                                                                                          |
| `generator_model_id` / `generator_model_version` | 指定された時だけ記録                                                                                                              |
| `opponent_model_id` / `opponent_model_version`   | 指定された時だけ記録                                                                                                              |
| `generation`                                     | 常に `0`                                                                                                                  |
| `created_at`                                     | 作成時刻（UTC、秒精度、`YYYY-MM-DDTHH:MM:SSZ`）                                                                                    |
| `license`                                        | 指定された利用条件                                                                                                               |
| `role`                                           | 指定された用途                                                                                                                 |
| `games_file_sha256`                              | 出力した games.jsonl の SHA-256（小文字64桁）                                                                                      |
| `game_count`                                     | 書き出した局数                                                                                                                 |
| `skipped_count`                                  | 対象外の行数                                                                                                                  |
| `games`                                          | 出力した行と同じ順の `game_id` と `series_id`。決め方は [Learning Cycle Core v1](LEARNING_CYCLE_CORE_V1.md) の「Dataset Registry への接続」です。 |

## エラー条件

| 条件                                       | 結果                          |
| ---------------------------------------- | --------------------------- |
| `--dataset-id` が規則に合わない                  | エラー（終了コード1）。ファイルを作りません。     |
| `--license` が空文字                         | エラー（終了コード1）                 |
| `--generator-*` または `--opponent-*` の片方だけ | エラー（終了コード1）                 |
| `--parent-dataset-id` の指定                | エラー（終了コード1）。未対応です。          |
| `--role` が規定外                            | エラー（終了コード2。argparse の引数エラー） |
| 全行が対象外                                   | エラー（終了コード1）。ファイルを作りません。     |
| 出力先に同名のファイルがある                           | エラー（終了コード1）。既存の出自を上書きしません。  |
| JSON として不正な行、読めないファイル                    | エラー（終了コード1）                 |

正常終了は終了コード0です。

## 実測の確認

- 実際の usi_match（hao 対 11mini、持ち手制 10 秒、2 局、`moves` つき）の出力に対して書き出しを実行しました。
- 結果は 2 局を書き出し、`skipped_count` は 0 でした。各行の `moves` の長さは `plies` と一致し、`games_file_sha256` は書き出したファイルと一致しました。
- 確認に使った `license` は一時的な値で、リポジトリには残していません。本番の license は利用者が指定します。

## 未対応

- この CLI は Dataset Registry への登録を含みません。学習サイクルでは `cycle_launch.py` が公開します（[Learning Cycle Core v1](LEARNING_CYCLE_CORE_V1.md)）。
- `parent_dataset_id` による派生（`source_type` が `derived` の出力）は未対応です。
- リアルタイムの書き出しや、対局中の追記は対象外です。
- 入力ファイル自体の内容（局の妥当性、着手の合法性）は検査しません。
