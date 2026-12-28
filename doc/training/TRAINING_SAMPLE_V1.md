# Training Sample v1

- 目的: 経路履歴（PathHistory）を失わずに、1局面の学習sampleを保存する形式と JSON Lines の書き出しを定義します。
- 状態: 現行（v1）
- 最終確認日: 2026-12-28
- 関連: [経路履歴 v1](../ai/mine_learning/PATH_HISTORY_V1.md)、[Dataset Registry v1](DATASET_REGISTRY_V1.md)

## 要約

Training Sampleは、現在局面・初期局面からの着手列・候補手と評価値・選んだ手・結果・モデル情報を1件の記録にまとめます。着手列は経路履歴から取り込むため、同じ局面でも異なる経路を区別できます。保存形式は JSON Lines（1行1sample）です。書き出し時に読み直して内容が一致した場合だけ公開します。

## 目的と範囲

- 解決する問題: 学習データから経路の情報が消え、同じ局面の別経路を区別できないことを防ぎます。
- 対象: sampleの形式、検証規則、JSON Lines への変換と書き出し、PathHistory からの生成。
- 対象外: Dataset Pool の登録・分割（[Dataset Registry v1](DATASET_REGISTRY_V1.md) の範囲）、着手の合法性の検査、SFENの盤面部分の解釈、学習器の入力変換。

## 実装の場所

- ヘッダ: `tools/training_sample/include/kadoka/training_sample/training_sample.hpp`
- 実装: `tools/training_sample/src/training_sample.cpp`
- CMake: `kadoka_shogi_training_sample`（依存: `kadoka_shogi_ai_package`、`kadoka_shogi_json`）
- テスト: `tests/training_sample_test.cpp`（ctest 名 `training_sample_test`）

## schema

| 項目                       | 型         | 必須  | 内容                                        |
| ------------------------ | --------- | --- | ----------------------------------------- |
| `schema_version`         | 整数        | 必須  | sample形式の版。現在は `1` のみ                     |
| `history_format_version` | 整数        | 必須  | 経路履歴の保存形式の版。現在は `1` のみ                    |
| `format_id`              | 文字列       | 必須  | 経路履歴の形式識別名（例: `kadoka.path_history.full`） |
| `position_sfen`          | 文字列       | 必須  | 現在局面のSFEN                                 |
| `moves_usi`              | 文字列の配列    | 任意  | 初期局面からの着手列。初期局面のみなら空                      |
| `initial_position_sfen`  | 文字列       | 必須  | 履歴の開始局面のSFEN                              |
| `side_to_move`           | 文字列       | 必須  | 現在の手番。`b`（先手）または `w`（後手）                  |
| `candidates`             | オブジェクトの配列 | 必須  | 候補手。各要素は `move_usi`（文字列）と `score`（有限な数値）  |
| `chosen_move`            | 文字列       | 必須  | 選んだ着手。`candidates` の `move_usi` のいずれかと一致  |
| `result`                 | 整数        | 必須  | 手番側から見た結果。`1` 勝ち、`0` 引き分け、`-1` 負け         |
| `model_id`               | 文字列       | 必須  | 学習・推論に使ったモデルの識別子                          |
| `model_version`          | 文字列       | 必須  | モデルの版                                     |

JSON の項目は上の順に書きます。未知の項目は拒否します。項目を増やすときは `schema_version` を上げます。

## 検証規則

`validate` は次の規則を検査し、違反したら `std::invalid_argument` を送出します。

1. `schema_version` と `history_format_version` は、既知の版（いずれも `1`）と一致すること。
2. `format_id`、`position_sfen`、`initial_position_sfen`、`side_to_move`、`chosen_move`、`model_id`、`model_version` が空でないこと。
3. `side_to_move` が `b` または `w` であること。
4. `moves_usi` の各要素が空でないこと。
5. 初期局面の手番から着手数の偶奇で求めた手番と、`side_to_move` が一致すること。さらに `position_sfen` の手番字句と一致すること。
6. `moves_usi` が空のとき、`position_sfen` が `initial_position_sfen` と一致すること。
7. `candidates` が空でなく、各 `move_usi` が空でなく、各 `score` が有限であること。
8. `chosen_move` が `candidates` に含まれること。
9. `result` が `1`、`0`、`-1` のいずれかであること。

着手の合法性と盤面の正しさは検査しません。手番は SFEN の字句だけから判定します。

## 変換規則

- `to_json_line` は `validate` の後、1行のJSONを作ります。改行は含みません。
- `score` は往復で同じ値に戻る最短の表記で書きます。
- `parse_json_line` は、重複キー・未知の項目・型の違い・小数や指数を使った整数項目を拒否します。その後で `validate` を行います。
- JSON の解析上限は1行16 MiBです。

## PathHistory からの生成

`from_path_history(history, initial_position_sfen, side_to_move, candidates, chosen_move, result, model_id, model_version)` は、履歴の `format_id()`、`moves_usi()`、`current_position_sfen()` を取り込みます。

- `PathHistory` は開始局面を保持しないため、呼び出し側が `initial_position_sfen` を渡します。直近N手の履歴では、保持している最初の着手の直前の局面を渡します。
- `history_format_version` は、`serialize()` の先頭headerにある版から読みます。`1` 以外は拒否します。

同じ経路から作った sample は、JSON行を経ても同じ内容になります。保存した着手列と途中局面から作り直した履歴は、元の `identity()` と一致します。

## exporter の形式

`write_json_lines` は、sampleごとに1行のJSONと改行を書きます。`export_json_lines(path, samples)` は次の順で動きます。

1. 同じディレクトリに `<path>.tmp` を書く。
2. `load_json_lines` で読み直し、件数と各sampleが元と一致するか確認する。
3. 一致した場合だけ `<path>.tmp` を `path` へ置き換える。

失敗した場合は `<path>.tmp` を削除し、既存の `path` の内容は変えません。読み込みは `read_json_lines` と `load_json_lines` を使います。空行は拒否します。エラーの文言には行番号を含めます。

## テスト観点

`tests/training_sample_test.cpp` は次を確認します。

- 全項目を持つsampleが、JSON行を経て同じ内容に戻ること。評価値が正確に戻ること。
- 空の `chosen_move`、候補にない `chosen_move`、範囲外の `result`、NaN・無限大の `score`、未知の `schema_version`、未知の `history_format_version` を拒否すること。
- JSON行で未知の項目・小数の `result`・NaN の字句を拒否すること。
- 全手履歴の経路情報が sample 経由で保たれ、同じ局面でも経路が違えば識別子と sample が異なること。直近N手の形式名と保持着手列が保たれること。
- 初期局面のみ（`moves_usi` が空）の sample が往復すること。
- exporter が複数件を書き出し、読み直して件数と内容が一致すること。同じ sample の書き出しがバイト単位で同じになること。既存ファイルを置き換えること。不正なsampleでは一時ファイルを残さず、ファイルも作らないこと。
- 存在しないディレクトリへの書き出しが `std::runtime_error` になること。

## Issue #58 の完了条件との対応

| 完了条件（#58）      | 実装                                                                 | 試験                                         |
| --------------- | ------------------------------------------------------------------ | ------------------------------------------ |
| sample schema   | `training_sample.hpp` の `TrainingSample`（`kSchemaVersion = 1`）       | `tests/training_sample_test.cpp` の検証規則の試験 |
| exporter        | `training_sample.hpp` の `export_json_lines`（読み直しの一致確認と置き換え）          | `test_exporter`（バイト単位の再現を含む）                |
| round-trip tests | `to_json_line` / `parse_json_line`、`from_path_history` と `load_json_lines` | `test_round_trip`、`test_path_history_identity`、`test_json_lines_stream` |

#58 の採用条件のうち、経路再現性は、保存した着手列から作り直した履歴が元の `identity()` と一致することと、同じ sample の書き出しがバイト単位で一致することで確かめます。下流効果（学習後の棋力や固有目的の改善）は、同一条件の未学習評価で測ります。学習器の [Trainer v1](TRAINER_V1.md)（#75）は `load_json_lines` で本形式を読み込みます。未学習評価を実行する runner（`tools/heavy_job/run_heavy_slot.sh`）は main に入っていないため、この実測は本Issueでは行っていません。閾値は実測後に定義します。

## Dataset Pool への保存の範囲（#58）

- 本Issueで実装したのは、Dataset Pool へ置く学習sampleの形式（JSON Lines ファイル）と、その書き出しです。Issue #58 本文の「Dataset Poolへ保存できる」は、この形式で満たします。
- `kadoka::dataset::DatasetRegistry`（[Dataset Registry v1](DATASET_REGISTRY_V1.md)）は、対局や学習データ本体を保存せず、メタデータだけを登録します。sample ファイルの置き場所と Registry へのメタデータ登録（`source_type` や `generator_model_id` の設定を含む）は、本書の対象外です。
- 登録の処理を本Issueで実装しない理由: Dataset Pool の配置（置き場所の命名と分割の規則）が設計書に定義されていないためです。依存先は Dataset Pool の配置規則（#58 の範囲外。Dataset Registry の利用側）です。この登録は、配置規則が決まった後の別Issueで扱います。

## 失敗時と互換性

- 未知の版の sample は読みません。版を上げるときは、読込側で旧版を扱うか、変換の手順を別に用意します。
- 書き出しに失敗した場合、既存ファイルは残ります。公開は同じファイルシステム内の rename で行うため、読み手には未完成のファイルが見えません。
- 電源断時の媒体への永続化は保証しません。
