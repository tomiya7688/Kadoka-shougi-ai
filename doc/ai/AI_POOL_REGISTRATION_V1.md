# AI Pool 登録情報 v1

- 状態: v1 実装済み（Issue #4）。変換・検査・試験を実装しました。Game Adapter、学習、League との接続は未実装です（依存: #66、#209 の main 取り込み、Game Adapter の各 Issue）。
- 最終確認日: 2026-12-25

## 要約

`kadoka.ai_pool_registration.v1` は、Kadoka Best の共通 AI Pool へ1手法1版を登録するための項目です。技術 manifest `kadoka.technique_manifest.v1`（#209）から変換して作ります。登録は手法の版（`technique_id@version`）単位で、具体的な checkpoint は含めません。checkpoint は `checkpoint` 項目で対応の有無と形式だけを持ちます。

## 目的

- 手法の manifest（#209）と、AI Pool に登録する項目を分けて定義します。
- 登録項目を検査できるようにし、同じ manifest からは同じ登録情報を作ります。
- 対局の組合せ、Rating、学習の実行は扱いません。それぞれ League、学習基盤の契約で扱います。

## 形式

| 項目 | 型 | 元の項目（#209） | 説明 |
| --- | --- | --- | --- |
| `format` | 文字列 | なし | `kadoka.ai_pool_registration.v1` 固定 |
| `entry_id` | 文字列 | `technique_id`、`version` | `technique_id@version`。一致しなければ違反 |
| `technique_id` / `version` | 文字列 | 同名 | 手法の識別子と版 |
| `games` | 配列 | `applicable_games` | 1件以上。othello、shogi、tetris のいずれか |
| `layer` | 文字列 | `layer` | raw、integrated、full、any |
| `role` / `information_type` | 文字列 | 同名 | #209 の列挙値 |
| `requires_training` / `training_cost` | bool / 文字列 | `training_required` / `training_cost` | 学習が必要なら cost は none 以外 |
| `inference_cost` / `stochasticity` | 文字列 | 同名 | #209 の列挙値 |
| `confidence_supported` | bool | `confidence_support` | 確信度を出せるか |
| `variants` | 配列 | `hardware.variants` | `{name, device, size_class}`。name は重複不可 |
| `requires_gpu` | bool | `hardware.gpu_required` | GPU 必須か |
| `checkpoint` | オブジェクト | `checkpoint_support` | `{supported, format}` |
| `compatible_capabilities` | 配列 | `compatible_adapter_capabilities` | Game Adapter 能力の宣言 |
| `source_reference` | 文字列 | `source.reference` | 出典の参照先 |
| `license` | 文字列 | `license` | ライセンス |
| `review_status` / `reviewed_games` | 文字列 / 配列 | `cross_game_review` | reviewed の時は reviewed_games が1件以上、games の範囲 |

## 変換と検査

- `to_registration(manifest)` は、変換元に必須項目と format があるかを確かめ、登録情報を作り、その結果を `validate_registration` で検査します。違反があれば `ValueError` を返します。
- `validate_registration(data)` は、未知の項目、欠落項目、列挙値、entry_id の一致、学習の要否と cost の整合、variant の重複、reviewed の範囲を検出します。違反は `PRxxx 項目: 説明` の文字列で返します。
- CLI は `python3 tools/ai_pool/ai_pool_registration.py <manifest.json>...` で、登録情報の JSON 配列を標準出力へ書きます。違反があれば標準エラーへ出し、終了コード 1 を返します。

## 既定値と退けた案

- 既定値（仮の値）: 登録情報の項目名と列挙値は、#209 の `kadoka.technique_manifest.v1` に合わせました。#209 が main に入っていないため、列挙値は `tools/ai_pool/ai_pool_registration.py` に写しています。#209 の schema を変えた時は同時に更新します（#4）。
- 退けた案 1: #209 の `technique_manifest.py` を import して検査を共有する案。#209 がまだ main に無いため退けました。main に入った後で共有へ置き換えられるよう、列挙値の定義を1箇所にまとめました。
- 退けた案 2: 登録情報に `registration_state`（候補、承認済みなど）を持たせる案。承認の運用は AI Pool の審査の契約で決めるため、今回は持たせません。
- 退けた案 3: checkpoint の具体的なパスを登録情報に含める案。checkpoint は手法と分けて参照する方針（#209）に合わせ、含めません。

## 選んだ枝と理由

- 作業枝: `claude/ai-issue-4-cont-1798200000`。既存の `origin/kadoka/issue-4-best-manifest-v1` の先頭（925698d）から出し、`origin/main` を取り込みました。既存枝は main の祖先だったため、取り込みは fast-forward でした。
- 既存枝には Kadoka Best manifest（`tools/kadoka_best`、`doc/ai/KADOKA_BEST_MANIFEST_V1.md`）があり、Issue #4 の本文の3層構成はこれで扱います。本ページの AI Pool 登録情報は、#209 の文書が「#4 の登録項目」と書いた範囲を扱います。

## 試験

- `tests/ai_pool_registration_test.py`（CTest の `ai_pool_registration_test` に登録）。
- 変換の項目対応、学習が必要な手法、決定性、JSON の往復、欠落・形式違い・非オブジェクトの拒否、検査の各違反、CLI の終了コードを確かめます。

## 残りの依存項目

- #209 の technique manifest が main に入った後、列挙値の二重定義を共有の import に置き換えます（#4）。
- Game Adapter の能力名（`compatible_capabilities`）の登録先（#4 と Game Adapter の Issue）。
- 学習との統合、AI Pool への実際の登録処理、confidence の実利用は、依存先（#66 の学習基盤、Game Adapter、StrategyEngine）が揃うまで未実装です。
