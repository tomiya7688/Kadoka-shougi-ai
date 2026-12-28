# AIモデルメタデータ v1 の既定値と判断の記録（Issue #22）

- 目的: 共通メタデータ `kadoka.ai_metadata.v1` で仕様が足りなかった値について、既定値・理由・退けた案を残します。
- 状態: v1 の判断記録（実装済みの検査と同じ内容）です。
- 最終確認日: 2026-12-28
- 関連: [AIモデルメタデータ（正本）](../specifications/AI%E3%83%A2%E3%83%87%E3%83%AB%E3%83%A1%E3%82%BF%E3%83%87%E3%83%BC%E3%82%BF.md)、[AI Model Metadata（要約）](../specifications/AI_MODEL_METADATA.md)

## 要約

共通項目の型と必須性は正本に定めます。この文書は、正本に書かれていない既定値（日付の形式、ライセンスの書き方、benchmark の扱い、既存 manifest との照合対応）の判断を残します。どの判断も、兄弟 repo の名前と意味を変えないことを優先しました。

## 対象と対象外

| 項目                              | 扱い                                                  | 根拠              |
| ------------------------------- | --------------------------------------------------- | --------------- |
| 共通 schema の草案（必須・任意項目、型）        | 正本に定義済み                                             | Issue #22 の完了条件 |
| game 固有の拡張点（`game_extension`）   | 定義済み。中身はゲームごとに決める                                   | Issue #22 の完了条件 |
| provenance / license 項目         | 定義済み                                                | Issue #22 の完了条件 |
| 将棋の既存 manifest との整合確認           | 実装（`check_manifest_consistency`、CLI の `--manifest`） | Issue #22 の完了条件 |
| 盤面からの特徴量、探索、学習、対局評価、GUI、統合      | 対象外（後続の Issue。依存のため）                                | 依頼の範囲外          |
| 兄弟 repo の検査の同期（Othello の数値検査など） | 対象外（他 repo の変更になるため）                                | 非対象             |

## 既定値の判断

### 1. `created_at` は日付のみ（`YYYY-MM-DD`）

- 採用: 日付のみの文字列。検査は正規表現で形式を確かめ、暦に存在する日付かも確かめる（`2026-02-30` は拒否する）。
- 退けた案: RFC 3339 の日時（時刻とタイムゾーンを含む）。時刻まで要るのは学習時刻の追跡だけで、metadata の横断識別には日付で足りるため退けました。兄弟 repo の既存 validator も日付で揃っています。

### 2. `license` は文字列か `technical` を持つ辞書

- 採用: 単一のライセンスは文字列。技術モデルとキャラクター等で条件が違う場合だけ `{"technical": "...", "character": "..."}` のように分ける。`technical` は必須。
- 退けた案: 常に辞書にする案。単純な例で読みにくくなるため退けました。

### 3. `dataset_provenance` と `benchmark_results` は配列、既定は空配列

- 採用: 両方とも配列。`dataset_provenance` の各要素は `dataset_id` を必須とし、`recipe_id`、`sha256` は推奨。`benchmark_results` の要素の形は v1 では定めず、比較条件を再現できる情報を含めることだけを求める。
- 退けた案: `benchmark_results` の数値の有限性を Othello と同じく検査する案。将棋の benchmark の形がまだ決まっていないため、今は型だけを検査し、数値の検査は benchmark の形を決める Issue で行う。

### 4. `determinism` が無いときは「未指定」

- 採用: 項目が無いことを「再現性は保証しない」と読む。ある場合は `seed_supported`、`mode` などの自由なオブジェクトとし、値の列挙は定めない。
- 退けた案: 必ず記録させる案。既存の例と既存の検査を壊すため退けました。

### 5. 端末固有の絶対パスは全体で拒否する

- 採用: `/`、`~/`、`C:\`、UNC（`\\server\share\`）、`file://` を、値の先頭だけでなく文中の区切りの直後でも拒否する（META109）。`http://`、`https://` の URL は先に取り除くため対象外。
- 退けた案: 値の先頭だけを調べる案。説明文に埋め込んだ端末のパスが漏れるため退けました。
- 退けた案: 項目ごとに許す案。漏れやすく、重みや端末の情報が混入するため退けました。

### 6. 既存 manifest との照合対応

`kadoka.model_manifest.v1`（`models/examples/model_manifest_v1.json`）と重複する項目は、次の対応で値が一致することを検査します（`check_manifest_consistency`、CI の `--manifest`）。

| metadata 側                     | manifest 側         | エラーコード  |
| ------------------------------ | ------------------ | ------- |
| `model_id`                     | `model_id`         | META120 |
| `model_version`                | `model_version`    | META121 |
| `architecture`                 | `model_type`       | META122 |
| `license`（文字列、または `technical`） | `license`          | META123 |
| `source.repository`            | `source_reference` | META124 |
| `runtime_requirements.runtime` | `runtime_id`       | META125 |
| `distribution.kind`            | `source_kind`      | META126 |

どちらかに値が無い項目は比べません。manifest にだけある項目（`artifact_sha256`、`min_memory_mb` など）は metadata の対象外です。
`--manifest` に渡すファイルは `schema` が `kadoka.model_manifest.v1` のオブジェクトだけを受け付けます（META127）。退けた案は、そのまま読み飛ばす形です。別のファイルを指定しても比較項目が無いまま OK になり、確認できたと誤って読まれるため退けました。

退けた案: manifest の全項目を metadata に写す案。実行用の情報を二重に持つことになるため退けました。

## 検査

- 単体試験: `tests/family_metadata_test.py`（Python 標準の unittest）
- CI: `.github/workflows/ci.yml` の「Validate family model metadata」が `--manifest` 付きで同梱例を検査します。
