# Dataset Recipe Resolver v1

- 目的: 学習・検証などの分割で使う Dataset 混合の宣言（recipe）を、dataset pool の catalog と照合し、具体的な digest・重み・件数を持つ決定的な解決済み計画に変換する仕組みを定めます。
- 状態: 現行（v1）。実装とテスト（`dataset_recipe_resolver_test`）を備えます。
- 最終確認日: 2026-12-28

> **この文書は日本語正本（canonical document）です。** Dataset Recipe Resolver の仕様については、この日本語版を正として扱います。

## 要約

Dataset Recipe Resolver は、recipe の各 source（dataset_id、固定したい digest、用途、重み、件数範囲）を dataset pool の catalog（dataset_id、digest、用途、レコード数）と照合する純粋な関数です。解決に成功すると、dataset_id の昇順に並んだ具体的な digest のリストと、重み・正規化重み・合計件数を持つ計画を返します。失敗すると、欠落、用途の不一致、重みの不正、重複宣言、digest の不一致などを構造化されたエラーとして返します。例外は、直列化の入力が不正な場合にだけ送出します。計画は `kadoka.dataset_resolved_plan` の version 1 として決定的な JSON に直列化でき、読み込み時は未対応の版・schema・未知のキー・整合性違反を拒否します。

## 目的と範囲

この仕組みは、学習入力の構成を「どの Dataset の、どの digest を、どの比率で使うか」として固定するために使います。同じ recipe と同じ catalog からは、宣言の並び順に関係なく同じ計画が得られます。

範囲に含むもの:

- recipe の検査（空、識別子、重複宣言、重みの有限性と正値、重み合計）
- catalog との照合（欠落、用途、固定 digest、件数範囲、catalog 内の重複）
- 解決済み計画の生成（dataset_id 順、正規化重み、合計件数のオーバーフロー検査）
- 計画の JSON 直列化と、厳格な読み戻し

範囲に含まないもの:

- Dataset の実体の読み書き、ファイルの入出力（呼び出し側が文字列を受け渡す）
- 複数 seed の管理。重み付き選択は単一 seed の列を返す関数だけを範囲に含む（後述）
- catalog の作成と digest の計算
- CMake への組み込み（登録済み）

## 入力

### recipe

`DatasetRecipe` は次の項目を持ちます。

| 項目                                   | 内容                                |
| ------------------------------------ | --------------------------------- |
| `schema_version`                     | recipe 構造の版。現在は 1。復元時には検査しない      |
| `split_policy.role`                  | 対象分割の用途。全 source の用途がこれと一致する必要がある |
| `split_policy.require_pinned_digest` | true の場合、全 source に固定 digest が必要  |
| `sources`                            | 混合に使う source の一覧。並び順は結果に影響しない     |

各 source（`DatasetRecipeSource`）は、`dataset_id`、`expected_digest`（空文字は固定しないことを表す）、`role`、`weight`、`filter`、`max_share` を持ちます。`filter` は `min_record_count` と `max_record_count` で、`max_record_count` が 0 の場合は上限がありません。`max_share` は正規化重みの上限（source limit）で、0 より大きく 1 以下です。既定の 1 は上限なしです。

### catalog

`DatasetCatalogEntry` は、`dataset_id`、`digest`、`role`、`record_count` を持ちます。catalog は dataset pool 上の Dataset 実体の一覧です。

## 解決の手順

解決（`resolve_dataset_recipe`）は次の順に行います。

1. recipe の source が空なら `empty_recipe` を報告します。
1. catalog を dataset_id で索引化します。空の dataset_id や digest は `invalid_identifier`、同じ dataset_id の複数登録は `duplicate_catalog_entry` として報告し、その ID は解決対象から外します。
1. source を dataset_id で並べ替え、同じ ID の宣言を検出します。空の ID は `invalid_identifier`、重複は `duplicate_source` として報告します。
1. 重複のない source の重みを検査します。有限かつ正でない重みは `invalid_weight` です。1件でも不正なら合計の検査は行いません。
1. 重みが全て正しい場合、その合計を検査します。合計が有限かつ正でなければ `invalid_weight_sum` です。
1. source ごとに、用途（分割方針と catalog の両方）、固定 digest の要否と一致、件数範囲、catalog への存在を順に照合します。重みが不正な source（手順4）は、この照合を行いません。
1. source ごとに `max_share` を検査します。範囲外は `invalid_source_limit`、正規化重みが上限を誤差 1e-9 を超えて上回ると `source_limit_exceeded` です。超過の判定は、空の ID や重複が無く、重みと合計が正しい場合だけ行います。
1. 合計件数をオーバーフロー検査付きで求めます。溢れた場合は `record_count_overflow` です。
1. エラーを dataset_id の順に並べ、同じ ID の中では種別の宣言順に並べます。同じ ID で同じ種別が複数並ぶことがあります。エラーが 1 件も無い場合だけ、計画を作ります。

計画では、エントリは dataset_id の昇順に並びます。正規化重みは、各重みを全エントリの重みの合計で割った値です。

## エラー

| 種別                        | 意味                                |
| ------------------------- | --------------------------------- |
| `empty_recipe`            | source が 1 件も無い                   |
| `invalid_identifier`      | dataset_id または digest が空          |
| `missing_source`          | recipe の source が catalog に無い     |
| `role_mismatch`           | 用途が分割方針または catalog と一致しない         |
| `invalid_weight`          | 重みが有限かつ正でない                       |
| `invalid_weight_sum`      | 重み合計が有限かつ正でない                     |
| `duplicate_source`        | 同じ dataset_id が recipe で複数回宣言された  |
| `digest_mismatch`         | 固定 digest と catalog の digest が異なる |
| `digest_unpinned`         | 分割方針で固定が必要なのに固定 digest が無い        |
| `filter_rejected`         | 件数が範囲の外、または範囲の最小値が最大値を超えている       |
| `duplicate_catalog_entry` | catalog に同じ dataset_id が複数ある      |
| `record_count_overflow`   | 合計件数が uint64 を超える                 |
| `invalid_source_limit`    | `max_share` が 0 より大きく 1 以下でない     |
| `source_limit_exceeded`   | 正規化重みが `max_share` を超える           |

エラーは `DatasetResolveResult::errors` に入り、例外にはなりません。`ok()` はエラーが無く計画がある場合に true を返します。

## 解決済み計画と JSON

計画（`ResolvedDatasetPlan`）は、version、entries、合計件数、合計重みを持ちます。直列化は次の形です。キー順は固定です。

```json
{"schema":"kadoka.dataset_resolved_plan","version":1,"total_record_count":400,"total_weight":4,"entries":[{"dataset_id":"a","digest":"digest-a","role":"training","record_count":100,"weight":1,"normalized_weight":0.25},{"dataset_id":"b","digest":"digest-b","role":"training","record_count":300,"weight":3,"normalized_weight":0.75}]}
```

実数は 17 桁の有効数字で書くため、読み戻しで同じ値になります。

読み込み（`deserialize_dataset_resolved_plan`）は次を拒否します。

- JSON の構文エラー（先頭ゼロの整数と、ASCII 以外の `\u` エスケープを含む）、重複キー、未知のキー、深すぎるネスト
- schema 名が `kadoka.dataset_resolved_plan` でない
- version が 1 でない
- entries が空、dataset_id が昇順でない、または重複している
- 合計件数や合計重みが entries から再計算した値と一致しない
- 固定 digest が空
- 重みが有限かつ正でない、正規化重みが 0 以上 1 以下でない
- 正規化重みが `weight / total_weight` と誤差 1e-9 以内で一致しない、または正規化重みの合計が 1 から誤差 1e-9 以内にない（改ざんされた重みを通さないための照合）

書き出し（`serialize_dataset_resolved_plan`）も同じ検証を行い、不正な計画を文字列にしません。

## source limit の方式（Issue #48）

「source limit」は、1つの source が占める比率の上限として実装します。[学習データの出所](../training/TRAINING_DATA_SOURCES_V1.md)が求める「データ源別のサンプリング上限」と「外部棋譜の重みが上限を超えると拒否されること」を、recipe の解決で満たせるためです。比較した案は次のとおりです。

| 案                         | 判断                                                 |
| ------------------------- | -------------------------------------------------- |
| 正規化重みの上限を超えたら拒否する（採用）     | 宣言と実際の比率が常に一致し、結果が決定的です                            |
| 超過分を切り詰めて他の source へ配り直す  | 宣言した重みと実際の比率が黙って変わり、全 source が上限に達すると配り先がありません。不採用 |
| 抽出中に source ごとの回数の上限で打ち切る | 列の長さや seed で比率が変わり、解決の時点で誤りが分かりません。不採用             |
| recipe の source 数の上限とする   | 必要な数の根拠がなく、データ源の偏りを防げません。不採用                       |

上限の値は recipe が指定します。外部棋譜などの既定の上限値は、この仕組みでは決めません（#428）。`max_share` は recipe の正準形と hash に含めます。解決済み計画の JSON には含めないため、読み戻した計画では上限を再検査しません。

## 決定性

同じ recipe（source の並び順を除く）と同じ catalog からは、同じ計画と同じエラー一覧が得られます。source の宣言順を変えても、計画の JSON は同じです。エラーは dataset_id と種別の順に並ぶため、順序にも依存しません。

## 重み付き選択（Issue #48）

`select_weighted_dataset_stream` は、解決済み計画の正規化重みに従って Dataset の添字の列を作ります。

- 乱数は splitmix64 を自前で実装し、標準ライブラリの乱数分布は使いません（実装依存を避けるため）。
- 各回に \[0,1) の一様乱数を作り、正規化重みの累積和で区間を決めます。丸め誤差で届かない場合は末尾を選びます。
- 同じ計画と同じ seed からは同じ列になります。recipe の宣言順は計画の並び（dataset_id 順）に吸収されます。
- 不正な計画（空の entries や改ざんされた正規化重み）は `std::invalid_argument` を送出します。

検証は `tests/dataset_recipe_resolver_test.cpp` の「重み付き選択」の節で行います。

## recipe hash（Issue #48）

`canonical_dataset_recipe_json` は recipe を正準形の JSON にします。各 source を固定キー順の断片にして断片の文字列順に並べるため、宣言順を変えても同じ文字列になります。重みは 17 桁の有効数字で書きます。`dataset_recipe_hash` は正準形の UTF-8 バイト列を既存の `sha256_hex`（`dataset_transformer.hpp`）で要約し、小文字 16 進 64 桁を返します。recipe の妥当性は検査しません。catalog には依存しません。

固定値は次の入力で確かめます（別実装の Python `hashlib` で求めた値）。

- 正準形: `{"schema":"kadoka.dataset_recipe","schema_version":1,"split_policy":{"role":"training","require_pinned_digest":false},"sources":[{"dataset_id":"a","expected_digest":"","role":"training","weight":1,"filter":{"min_record_count":0,"max_record_count":0},"max_share":1},{"dataset_id":"b","expected_digest":"digest-b","role":"training","weight":3,"filter":{"min_record_count":0,"max_record_count":0},"max_share":1}]}`
- SHA-256: `5adfcbcf8a1642d745eb985864b81fa7ac60aefb86bc12fafb8df51397ecdf3a`

## 検証

テストは `tests/dataset_recipe_resolver_test.cpp` にあります。次を確認します。

- 正常な解決、並び順、正規化重み、合計件数
- 宣言順を変えても同じ直列化結果になること
- 固定 digest の一致と不一致、固定の要否
- 欠落、用途の不一致（分割方針と catalog）
- 重みの 0、負、NaN、無限大、合計のオーバーフロー
- source の上限（超過、境界の一致、範囲外の値）
- 重複宣言、件数範囲の各条件、catalog の重複と空、件数のオーバーフロー
- 直列化の固定形式、読み戻し、文字列のエスケープ往復
- 未対応の版・schema、形式違反、整合性違反の拒否
- recipe hash: 宣言順に依存しない正準形、固定の SHA-256、重み・固定 digest・件数範囲・用途・分割方針の変更による値の変化

## 関連

- 上位の学習 recipe: `tools/training_recipe/include/kadoka/training/training_recipe.hpp`（既存の `DatasetRecipeWeight` と `DatasetRegistryReference` を参照する設計で、今回は変更していません）
- Dataset の出自管理: `tools/dataset_registry/include/kadoka/dataset/dataset_registry.hpp`（`DatasetRole` を再利用しています）
