# AI Technique Manifest v1

- 目的: AI 手法をゲームの横断で検索、比較、移植できるように、手法の定義を機械可読な manifest として書く形式と検査を定めます。
- 状態: 実装済み（Issue #209）。schema、検証、例、AI Pool 用の変換を含みます。
- 最終確認日: 2026-12-23

> 要約: AI 手法（Technique）の定義を JSON の manifest に書き、`tools/technique_manifest/validate_technique_manifest.py` で検査します。手法と具体的な checkpoint は分けて扱い、manifest には checkpoint の実体を書きません。ライセンスと出典は必須です。CPU 版（GPU が使えない時の予備）と GPU 版を variant として宣言します。検証に通った manifest は、AI Pool 登録用の要約へ変換できます。

## 対象読者と使い方

- 手法を追加する人は、`tools/technique_manifest/examples/` の例をひな形にして manifest を書き、次のコマンドで検査します。

```text
python3 tools/technique_manifest/validate_technique_manifest.py <manifest.json>...
```

- 有効なら `OK <パス>` を出して終了コード 0 を返します。無効なら、場所・コード・理由を標準エラーへ出して終了コード 1 を返します。
- 単体テストは `python3 -m unittest tests/technique_manifest_test.py` で実行します。
- AI Pool へ登録する人は `to_ai_pool_entry` を使います。無効な manifest は変換せず `ValueError` にします。

## 境界

- manifest は手法の定義です。学習済みの重み、checkpoint の場所、対局の成績は含めません（手法と checkpoint の分離）。未知の項目は `TM003` で拒否するため、checkpoint の項目を書くと無効になります。
- 対象ゲームは現時点で `shogi`、`othello`、`tetris` です（`technique_manifest_v1.schema.json` の `games`）。
- Game Adapter が宣言する capability の名前は、`adapter_capabilities` に文字列として書きます。名前の正式な一覧は未決です（後述）。
- 手法の強さの評価（対局成績）は `experiment_evidence` に参照として書き、数値の本体は持ちません。

## 項目

検証規則の正本は `tools/technique_manifest/technique_manifest_v1.schema.json` です。`schema` は `kadoka.ai_technique_manifest`、`schema_version` は 1 で固定です。

| 項目                       | 型と許可値                                                                    | 説明                             |
| ------------------------ | ------------------------------------------------------------------------ | ------------------------------ |
| technique_id             | 小文字英字で始まる英数字とアンダースコア                                                     | 手法の ID                         |
| version                  | 空でない文字列                                                                  | 手法の版                           |
| name, summary            | 空でない文字列                                                                  | 表示名と要約                         |
| applicable_games         | `shogi`、`othello`、`tetris` の重複なし配列（1件以上）                                 | 対象ゲーム                          |
| information_type         | `full_state`、`partial_observation`、`raw_image`                           | 観測の種類                          |
| role                     | `move_selector`、`searcher`、`evaluator`、`trainer`、`analyzer`              | 手法の役割                          |
| layer                    | `observation`、`representation`、`search`、`decision`、`learning`、`analysis` | パイプラインの位置                      |
| training_required        | 真偽値                                                                      | 学習が必要か                         |
| training_cost            | `none`、`low`、`medium`、`high`                                             | 学習費用                           |
| inference_cost           | `low`、`medium`、`high`                                                    | 推論費用                           |
| stochasticity            | `deterministic`、`seeded`、`stochastic`                                    | 乱数の扱い                          |
| confidence_support       | 真偽値                                                                      | 確信度を出せるか                       |
| checkpoint_support       | 真偽値                                                                      | checkpoint を保存、復元できるか          |
| variants                 | `variant_id`、`device`（cpu/gpu）、`weight`（light/heavy）の配列（1件以上）            | 実行形態                           |
| input_contract           | `observation`、`format`                                                   | 入力の契約                          |
| output_contract          | `kind`（move/move_scores/evaluation/report）、`format`                      | 出力の契約                          |
| strengths, failure_modes | 空でない文字列の配列（1件以上）                                                         | 長所と失敗の型                        |
| source                   | `project`、`origin_doc`、`license`（必須）、`upstream_url`（任意）                  | 出典とライセンス                       |
| experiment_evidence      | `evidence_id`、`summary`、`result_ref` の配列（空も可）                            | 実験の根拠の参照                       |
| cross_game_review        | `status`（not_started/in_review/approved/rejected）、`reviewed_games`       | ゲーム横断のレビュー状態                   |
| adapter_capabilities     | capability 名の配列（1件以上）                                                    | 対応する Game Adapter の capability |

## 検証規則

- 必須項目の不足（`TM002`）、未知の項目（`TM003`）、型の誤り（`TM004`、`TM010`、`TM013`、`TM014`）、許可値の誤り（`TM012`）、パターンの誤り（`TM011`）、重複（`TM015`）を検査します。
- `training_required` が false なら `training_cost` は `none` です。true なら `none` にできません（`TM020`）。
- 学習が必要な手法は `checkpoint_support` が true である必要があります（`TM021`）。
- `reviewed_games` は `applicable_games` の部分集合です（`TM022`）。`status` が `approved` なら、全対象ゲームが `reviewed_games` に入る必要があります（`TM023`）。
- `variants` には CPU で動く版を1つ以上含めます（`TM025`）。GPU が使えない時の予備を残すためです。
- 読めない JSON は `TM000` で報告します。

## AI Pool 用の変換

`to_ai_pool_entry` は、検証済みの manifest から次の項目だけを取り出します。`technique_id`、`version`、`name`、`applicable_games`（schema の順）、`variants`、`training_required`、`checkpoint_support`、`confidence_support`、`adapter_capabilities`、`source_project`、`license` です。checkpoint の実体は含みません。

## 例

- `tools/technique_manifest/examples/alpha_beta_search.json`: 学習が不要で、決定的に動く αβ 探索（`doc/ai/tree/ALPHA_BETA_SEARCH_V1.md`）。
- `tools/technique_manifest/examples/not_minus.json`: seed で候補順が決まるノットマイナス（`doc/ai/tree/NOT_MINUS_V1.md`）。
- `tools/technique_manifest/examples/trainable_evaluator_example.json`: 学習が必要で、GPU 版と CPU の予備版を持つ記入例。実在の AI 手法を表すものではありません。

## 未決事項

- AI Pool（Issue #4）の登録形式は、この manifest の変換結果と照らして決める必要があります。現時点の変換は要約であり、#4 の形式とは一致する保証がありません。
- Game Adapter の capability 名の正式な一覧はまだありません。現時点では例の名前をそのまま使っています。
