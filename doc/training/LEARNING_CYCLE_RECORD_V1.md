# Learning Cycle Record v1

- 目的: 1回の学習サイクルで使ったデータセットとチェックポイントを、学習前後の採用判定の結果と一緒に1つの記録へまとめる CLI の仕様を定義します。
- 状態: 現行（v1）
- 最終確認日: 2026-12-17
- 関連: [League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)、[League Dataset Export v1](LEAGUE_DATASET_EXPORT_V1.md)、[Training Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md)

## 要約

`tools/league_learning/learning_cycle_record.py` は、学習に使ったデータセットの manifest、チェックポイントのID、学習前後の `summary.json` を受け取り、採用判定（[Adoption Gate](LEAGUE_LEARNING_ADOPTION_V1.md)）を行ったうえで、結果と入力の指紋（SHA-256）を1つの JSON 記録に書き出します。判定が `reject` の記録には `decision` として `reject` を書き、採用扱いの項目は作りません。学習そのものは起動せず、学習前後の `summary.json` は外から渡します。

## 目的と範囲

- 解決する問題: Issue #428 の「学習に使ったデータセットと使ったチェックポイントを、結果と一緒に記録する（再現できること）」と、「学習前後の比較を自動で行い、悪化した更新を採用しない」を、1つの記録にまとめます。
- 対象: manifest と summary の読み込み、採用判定の呼び出し、入力の SHA-256 の計算、記録 JSON の書き出し、終了コードの決定。
- 対象外: 学習の起動、チェックポイントの実体の保存、Dataset Registry への登録、リアルタイムの契機判定（[League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md) の役割）。

## 入力

| 引数                   | 必須  | 内容                                                                                                                                  |
| -------------------- | --- | ----------------------------------------------------------------------------------------------------------------------------------- |
| `--dataset-manifest` | はい  | [League Dataset Export v1](LEAGUE_DATASET_EXPORT_V1.md) が出した `<dataset_id>.manifest.json`。`dataset_id` と `games_file_sha256` を読みます。 |
| `--checkpoint-id`    | はい  | 学習に使ったチェックポイントのID。空文字や空白だけの値はエラーにします。                                                                                               |
| `--before`           | はい  | 学習前の `summary.json`。同じフォルダの `games.jsonl` を読みます。                                                                                    |
| `--after`            | はい  | 学習後の `summary.json`。同じフォルダの `games.jsonl` を読みます。                                                                                    |
| `--metric`           | はい  | 採用判定に使う指標。`win_rate` または `time_forfeit_rate` のみで、既定値はありません。                                                                         |
| `--min-gain`         | はい  | 採用に必要な改善量の下限。0 以上の数で、既定値はありません。                                                                                                     |
| `--min-games`        | はい  | `before` と `after` の両方に必要な最少局数。1 以上で、既定値はありません。                                                                                     |
| `--out`              | はい  | 書き出す記録 JSON。既存のファイルは上書きせず、あればエラーにします。                                                                                               |

manifest が無い、JSON でない、`dataset_id` や `games_file_sha256` が空でない文字列でない場合は、記録を作らずにエラーにします。

## 記録の項目

記録は UTF-8 の JSON で、次の項目を持ちます。

- `created_at`: 記録を作った時刻（UTC の ISO 8601 文字列）。
- `dataset`: `dataset_id` と、manifest の `games_file_sha256`。
- `checkpoint_id`: `--checkpoint-id` の値。
- `inputs`: `before_summary_sha256` と `after_summary_sha256`（summary.json のファイル内容の SHA-256）、`metric`、`min_gain`、`min_games`。
- `judgement`: 採用判定の結果。`decision`、`metric`、`before_value`、`after_value`、`gain`、`games_before`、`games_after`、`reason` を持ちます。

`judgement` の値は [League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md) の判定関数が返したものをそのまま使います。

## 判定の扱い

- `adopt`: 改善量が正で、`--min-gain` 以上のときです。記録の `decision` は `adopt` になります。
- `reject`: 改善しない、または改善量が `--min-gain` 未満のときです。記録の `decision` は `reject` になり、採用を示す項目は作りません。
- `undetermined`: `before` または `after` の局数が `--min-games` 未満のときです。`before_value`、`after_value`、`gain` は `null` になります。判定できなかった記録も作ります。

判定は指標1つだけで行います。別の指標の悪化は `reason` に書かれますが、判定には使いません。

## 終了コード

| 終了コード | 意味                                                                                | 記録ファイル                   |
| ----- | --------------------------------------------------------------------------------- | ------------------------ |
| 0     | `adopt`                                                                           | 作る                       |
| 1     | `reject`                                                                          | 作る                       |
| 2     | `undetermined`                                                                    | 作る                       |
| 2     | 入力エラー（manifest・summary・games.jsonl の不備、`--checkpoint-id` の空文字、既存の `--out`、書き出し失敗） | 作らない（既存の `--out` は変更しない） |

入力エラーの理由は標準エラーに出します。`--min-gain` の負の値などの引数エラーは、argparse の終了コード 2 で終わります。

## 未対応

- 学習の起動（学習の実行は別の仕組みが行います）。
- チェックポイントの実体の保存と管理（[Training Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md) が扱います）。
- Dataset Registry への登録（[Dataset Registry v1](DATASET_REGISTRY_V1.md) が扱います）。
- リアルタイムの契機判定（対局数の累計による判定は [League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md) が扱います）。
- 記録の再読込と再判定。

## 学習スモーク実行の記録（#428）

- 実施: 既存の受け口 `tools/learning_core/trainer.py`（CLI）を、合成データ（各 64 行、`write_shard` で作成）で 1 回だけ回しました（#428）。GPU は使わず、`taskset -c 0` と `nice -n 19` の下で、時間上限 240 秒（`KADOKA_LEARN_TIME_LIMIT_SEC`）を付けました（#428）。
- 条件: `residual_mlp`、in-shape 2×3×3、policy-dim 9、width 16、depth 1、seed 428、light と official の各 1 エポック（#428）。
- 結果（仮の値。合成データの動作確認であり、棋力の評価ではありません（#428））: 終了コード 0（#428）、実行時間 約 8.2 秒（#428）、結果 JSON は 64 行、学習履歴は 2 件（#428）。
- 未実施（#428）: リーグ結果による実データでの学習、`learn_cycle.py` / `learn_slot.py` / `learn_cycle_test.py`（依頼文の名前。リポジトリに存在しません）の実行。
