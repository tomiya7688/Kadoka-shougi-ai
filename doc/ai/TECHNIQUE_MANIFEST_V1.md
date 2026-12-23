# AI Technique Manifest v1

- 目的: AI 手法の性質を、ゲームを越えて検索・比較・移植できるように、1手法1ファイルの JSON Manifest として記録する形式を定めます。
- 状態: 設計案（Issue #209、親 #205）。承認: 未承認（主担当の判断待ち）
- 最終確認日: 2026-12-23
- 関連: [AI手法カタログと Strategy / Trainer 共通 I/F v1](AI_TECHNIQUE_CATALOG_V1.md)（上位設計）、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)（変更しない）、[Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md)

## 要約

Technique Manifest は、手法の性質（適用ゲーム、情報の種類、役割、層、学習の有無、コスト、乱数性、確信度、checkpoint 対応、入出力、出典、実験の証拠、横展開の審査状態）を1つの JSON にまとめます。

- 手法と具体的な checkpoint は分けます。Manifest は「checkpoint を持てるか、必要か」だけを書き、学習済みファイルの実体は書きません。
- `ParticipantRegistry` は変更しません。Manifest は別ファイルとして置き、technique_id と version で参照します。
- 出典とライセンスは `source` に保持します。CPU / GPU、light / heavy の実行形態は `variants` で表します。
- C++ 側は `kadoka::technique` の型、書き出し（serialize）、読み込み（deserialize）、検査（validate）を提供します。

## 1. 目的と範囲

### 1.1 目的

- 手法を分類と性質で検索し、ゲーム間で比較・移植できるようにします。
- 手法の性質（学習で変わらないもの）と、個別の checkpoint（学習で変わるもの）を分けます。
- 出典とライセンスを保持し、横展開の審査状態を記録します。
- Kadoka Best の共通 AI Pool（#4）へ変換できる項目を揃えます。

### 1.2 範囲

- 対象: フィールド、列挙値、固定集合、検証規則、C++ の型と読み書き・検査、例の Manifest。
- 対象外: `ParticipantRegistry` の変更、AI Pool への登録処理（#4）、対局による評価（#214）、checkpoint の保存（`tools/checkpoint_store`）、JSON Schema ファイル（未解決事項 1）。

## 2. 形式

- 1ファイルに1手法を書きます。文字コードは UTF-8、最上位の値は1つのオブジェクトです。
- `format` は `kadoka.technique_manifest.v1` の固定値です。
- 定義していないフィールドは拒否します（未知のキーは読み込みエラー）。将来の追加は v2 で行います。
- 全フィールドが必須です。例外は `trainer_ref` だけで、値が無い場合は `null` を書きます。
- 入力全体は 1 MiB 以下とします（#209 仮の値）。

## 3. フィールド

| フィールド                      | 型             | 意味                                                     | 制約                                                                                           |
| -------------------------- | ------------- | ------------------------------------------------------ | -------------------------------------------------------------------------------------------- |
| `format`                   | 文字列           | 形式の識別子                                                 | `kadoka.technique_manifest.v1` 固定                                                            |
| `technique_id`             | 文字列           | 手法の識別子（`family.technique`）                             | `family` と `technique` を `.` で1つだけ区切る。各部は `[a-z][a-z0-9_]*`（#209 仮の値）                        |
| `version`                  | 文字列           | 手法の版                                                   | `major.minor.patch` の数字（#209 仮の値）                                                            |
| `applicable_games`         | 文字列配列         | 適用できるゲーム                                               | `shogi`、`othello`、`mahjong`、`chess`、`tetris` のいずれか。1件以上、重複なし                                 |
| `information_type`         | 文字列           | 情報の種類                                                  | `perfect`（完全情報）か `imperfect`（不完全情報）（#209 仮の値）                                                |
| `roles`                    | 文字列配列         | 役割                                                     | `policy`、`value`、`q`、`search`、`evaluator`、`trainer`、`router`、`orchestrator`、`data`。1件以上、重複なし |
| `layer`                    | 文字列           | 層（#205 2.3）                                            | `raw`、`integrated`、`full`、`any`                                                              |
| `classification`           | 文字列           | 分類（#205 2.1）                                           | `pure`、`reference`、`learning`。規則 V5 に従う                                                      |
| `learning`                 | 文字列           | 対局をまたぐ状態の持ち越し（#205 2.2 の 5）                            | `none`（持ち越さない）か `carry_over`（持ち越す）                                                           |
| `trainer_ref`              | 文字列または `null` | 使う Trainer の technique_id                              | 値があれば technique_id と同じ形式。`carry_over` では必須（規則 V6）                                            |
| `training_required`        | 真偽            | 学習（固定データでの学習を含む）が必要か                                   | 規則 V8                                                                                        |
| `training_cost`            | 文字列           | 学習のコスト                                                 | `none`、`low`、`medium`、`high`（#209 仮の値）。`training_required` が偽なら `none`                       |
| `inference_cost`           | 文字列           | 推論のコスト                                                 | `none`、`low`、`medium`、`high`（#209 仮の値）                                                       |
| `variants`                 | オブジェクト配列      | 実行形態（CPU / GPU、light / heavy）                          | 1件以上。`name` は重複なし                                                                            |
| `stochasticity`            | 文字列           | 乱数性                                                    | `deterministic`、`stochastic`                                                                 |
| `confidence_support`       | 真偽            | 確信度（#205 4.2 の `confidence`）を返すか                       | 真のとき `confidence` の範囲は [0, 1]（#205）                                                          |
| `checkpoint_support`       | オブジェクト        | checkpoint の対応。`supported`（使えるか）と `required`（無いと動かないか） | 規則 V9                                                                                        |
| `io_contract`              | オブジェクト        | 入出力の契約。`input` と `output` の配列                          | 固定集合（4 節）。両方とも1件以上、重複なし                                                                      |
| `strengths`                | 文字列配列         | 強み                                                     | 各要素は空でない文字列。空配列可                                                                             |
| `failure_modes`            | 文字列配列         | 弱点・失敗しやすい場面                                            | 各要素は空でない文字列。空配列可                                                                             |
| `adapter_capabilities`     | 文字列配列         | 対応する Game Adapter の機能（#205 4.3）                        | 固定集合（4 節）。1件以上、重複なし                                                                          |
| `source`                   | オブジェクト        | 出典。`project`、`license`、`reference`                     | 規則 V10                                                                                       |
| `experiment_evidence`      | オブジェクト配列      | 実験の証拠（#214 の記録への参照）。`id`、`summary`                     | 規則 V11。空配列可                                                                                  |
| `cross_game_review_status` | 文字列           | 横展開 Review の状態（#205 4.7、#77）                           | `unreviewed`（未確認）、`adopted`（採用）、`rejected`（不採用）、`on_hold`（保留）（#209 仮の値）                      |

`variants` の要素は、`name`（小文字英数字・`_`・`-`、先頭は英数字。#209 仮の値）、`device`（`cpu` か `gpu`）、`weight`（`light` か `heavy`）を持ちます。

`source` は `project`（出典の名前）と `license`（ライセンス表記）が空でないこと、`reference`（出典の場所。空文字可。#209 仮の値）を持ちます。個人情報（氏名、メールアドレス、個人のパス）は書きません。

## 4. 固定集合

| 対象                     | 値                                                                               | 出典                         |
| ---------------------- | ------------------------------------------------------------------------------- | -------------------------- |
| `io_contract.input`    | `state`、`legal_moves`、`limits`、`history`、`seed`（#209 仮の値）                       | #205 4.2 の DecisionRequest |
| `io_contract.output`   | `move`、`score`、`confidence`、`nodes`、`depth`、`info`（#209 仮の値）                    | #205 4.2 の Decision        |
| `adapter_capabilities` | `legal_moves`、`apply`、`outcome`、`side_to_move`、`state_key`、`features`（#209 仮の値） | #205 4.3 の Game Adapter    |

## 5. 検証規則

検査は次の規則を満たすかを見ます。違反は、フィールド名つきの文として全件を返します。

- V1: `format` が `kadoka.technique_manifest.v1` である。
- V2: `technique_id` と `version` が 3 節の形式に合う。
- V3: 配列の要素が固定集合に含まれ、1件以上（必要な項目のみ）、重複しない。
- V4: `variants` が1件以上で、`name` が形式に合い、重複しない。
- V5: `learning` が `none` なら `classification` は `pure` か `reference`。`learning` が `carry_over` なら `classification` は `learning`。
- V6: `learning` が `carry_over` なら、`trainer_ref` があり、`training_required` が真、`checkpoint_support.supported` が真、`training_cost` が `none` 以外。
- V7: `trainer_ref` に値があるなら technique_id と同じ形式である。
- V8: `training_required` が偽なら `training_cost` は `none`。
- V9: `checkpoint_support.required` が真なら `supported` も真である。
- V10: `source.project` と `source.license` が空でない。
- V11: `experiment_evidence` の `id` と `summary` が空でなく、`id` が重複しない。
- V12: `cross_game_review_status` が `adopted` なら `experiment_evidence` が1件以上ある（#205 4.7。移植先のリーグ評価を通すまで採用にしない）。
- V13: 文字列はすべて妥当な UTF-8 である。

## 6. Registry との関係

- Manifest は `ParticipantRegistry` の行を書き換えません。Registry 側は technique_id と version で Manifest を参照します。
- 変換の対応（#205 4.6）は次のとおりです。変換関数は本 v1 では作りません（#4 で扱う）。
  - `technique_id` の family → Registry の `family`。
  - `layer` → Registry の `layer`。
  - `learning` が `carry_over` のとき、checkpoint の識別子を `model_version` に入れる。それ以外は手法の識別子で埋める。
  - 学習の個体の既定の `kind` は `experimental`（#205 4.6）。

## 7. C++ 対応

- ヘッダ: `tools/technique_manifest/include/kadoka/technique_manifest/technique_manifest.hpp`
- 名前空間: `kadoka::technique`
- `TechniqueManifest`: 3 節のフィールドを保持する構造体。
- `validate_manifest(manifest)`: 5 節の規則を検査し、違反の一覧を返す。
- `serialize_manifest(manifest)`: 検査してから固定順序の JSON を作る。違反は `std::invalid_argument`。
- `deserialize_manifest(json)`: JSON を読み、未知のキー・型の違い・未知の列挙値・検査違反を `std::runtime_error` で拒否する。

## 8. 例

例の Manifest は `tests/fixtures/technique_manifest/examples/` にあります。ctest の `technique_manifest_test` が、それぞれを読み込んで検査し、書き出しと再読込で同じ内容になることを確かめます。

| ファイル                               | 内容                                                           |
| ---------------------------------- | ------------------------------------------------------------ |
| `alpha_beta_pure.json`             | Pure の探索（`search.alpha_beta`）。checkpoint を持たない。              |
| `td_learning_learning.json`        | Learning の値関数（`value.td_lambda`）。対局をまたいで持ち越し、checkpoint が必要。 |
| `linear_evaluation_reference.json` | Reference の評価関数（`evaluation.linear_logistic`）。固定の学習済みモデル。    |

例は、手法の実装が存在することを示しません。`td_learning_learning.json` と `linear_evaluation_reference.json` は、#211 で実装する前の形式確認に使います。

## 9. 仮の値（Issue #209）

| 項目                            | 仮の値                                            | 理由                                   | 確定先  |
| ----------------------------- | ---------------------------------------------- | ------------------------------------ | ---- |
| `technique_id` の形式            | `family.technique`、各部は `[a-z][a-z0-9_]*`（#209） | 既存の Registry の family と揃える（#205 4.6） | 主担当  |
| `version` の形式                 | `major.minor.patch` の数字（#209）                  | 版の比較を単純にする                           | 主担当  |
| `information_type`            | `perfect` / `imperfect`（#209）                  | 完全情報と不完全情報の2区分で足りると判断                | 主担当  |
| コストの段階                        | `none` / `low` / `medium` / `high`（#209）       | 段階の数を最小にする                           | 主担当  |
| `variants.name` の形式           | `[a-z0-9][a-z0-9_-]*`（#209）                    | 機械処理しやすい識別子にする                       | 主担当  |
| 入出力の固定集合                      | 4 節の値（#209）                                    | #205 4.2 と 4.3 の項目名に合わせる             | #208 |
| `source.reference`            | 空文字可（#209）                                     | 出典の場所が不明な手法を登録できるようにする               | 主担当  |
| `cross_game_review_status` の値 | 英語の4値（#209）                                    | 機械処理用の識別子。日本語の意味は 3 節の表を正本とする        | 主担当  |
| 入力サイズの上限                      | 1 MiB（#209）                                    | 過大な入力を読まないための安全側の既定値                 | 主担当  |

## 10. 未解決事項（主担当の判断）

1. JSON Schema ファイルの作成。#205 の 6 節は「JSON Schema と検証」としていますが、本 v1 は本文書と C++ の検査を正本とします。Schema ファイルは後続で追加します。
1. Registry への変換関数と参照の仕組み（#4 で決める）。
1. 分類の名称の統一（#205 7.1）。
1. 分類が設定で変わる手法（PUCT の prior、アンサンブルの重み）の扱い（#205 7.4）。

## 11. 検証

- C++ の試験 `technique_manifest_test` が、例の読み込み、書き出しと再読込の一致、各検査規則の違反、不正な JSON の拒否を確かめます。
- 文書の検査は `python3 tools/check_docs.py doc`、リンクの検査は `python3 tools/check_links.py doc/README.md` で行います。
