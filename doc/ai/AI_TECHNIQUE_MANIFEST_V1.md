# AI Technique Manifest v1

- 目的: AI 手法をゲーム横断で検索・比較・移植するための manifest の形式と検査を定めます。
- 状態: 実装済み（Issue #209）。schema、検査、例の manifest、設定 hash、AI Pool（競技個体 Registry）の登録情報への変換を実装しています。
- 最終確認日: 2026-12-28

> 要約: `kadoka.technique_manifest.v1` は、手法（technique）の性質を記録する JSON です。手法の具体的な checkpoint は manifest に含めず、参照として別に扱います。ライセンス・出典、CPU/GPU と light/heavy の variant、対応する Game Adapter capabilities を宣言します。検査は `tools/technique_manifest/technique_manifest.py` が行います。

この文書の日本語版が正本です。

## 目的と境界

- 手法は、ゲームや学習済みの重みに依らない性質（対象ゲーム、情報の種類、学習の要否、コスト、必要な入出力）で表します。
- 具体的な checkpoint（学習済みの重み、その版、その保存場所）は手法の manifest に含めません。checkpoint は、Preset manifest（[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)）と checkpoint 側の記録で扱います。manifest の `checkpoint_support` は、対応する形式の有無だけを示します。
- 手法の manifest は、対局の組み合わせ（League）を決めません。AI Pool への登録情報は、manifest と実行設定から「AI Pool への変換」の規則で作ります。

## 形式

```json
{
  "format": "kadoka.technique_manifest.v1",
  "technique_id": "alpha_beta_search",
  "version": "1.0.0",
  "applicable_games": ["shogi"],
  "information_type": "perfect",
  "role": "search",
  "layer": "any",
  "training_required": false,
  "inference_cost": "medium",
  "training_cost": "none",
  "hardware": {
    "cpu_supported": true,
    "gpu_supported": false,
    "gpu_required": false,
    "variants": [{"name": "cpu_light", "device": "cpu", "size_class": "light"}]
  },
  "stochasticity": "deterministic",
  "confidence_support": false,
  "checkpoint_support": {"supported": false, "format": null},
  "io_contract": {"input": "合法手と評価", "output": "最善手"},
  "strengths": ["同じ局面と深さで再現できる"],
  "failure_modes": ["評価関数の質に依存する"],
  "source": {"project": "Kadoka-shougi-ai", "reference": "doc/ai/tree/ALPHA_BETA_SEARCH_V1.md"},
  "license": "Apache-2.0",
  "experiment_evidence": [],
  "compatible_adapter_capabilities": ["legal_move_generation", "position_evaluation"],
  "cross_game_review": {"status": "not_reviewed", "reviewed_games": []}
}
```

| 項目                                | 意味                             | 値の範囲                                                                                          |
| --------------------------------- | ------------------------------ | --------------------------------------------------------------------------------------------- |
| `format`                          | 形式の名前                          | 固定値 `kadoka.technique_manifest.v1`                                                            |
| `technique_id`                    | 手法の安定した識別子                     | 小文字で始まり、小文字・数字・`_` だけ                                                                         |
| `version`                         | 手法の版                           | `MAJOR.MINOR.PATCH`                                                                           |
| `applicable_games`                | 対象ゲーム                          | `chess`、`mahjong`、`othello`、`shogi`、`tetris` の重複なし1件以上                                        |
| `information_type`                | 情報の種類                          | `perfect`、`imperfect`、`stochastic`                                                            |
| `role`                            | 手法の役割                          | `evaluation`、`value`、`q`、`policy`、`search`、`training_method`、`router`、`orchestrator`、`hybrid` |
| `layer`                           | 適用する層                          | `raw`、`integrated`、`full`、`any`                                                               |
| `training_required`               | 学習が必要か                         | 真偽値                                                                                           |
| `inference_cost`                  | 推論の計算量の目安                      | `low`、`medium`、`high`（境界は「計算量の段階」）                                                              |
| `training_cost`                   | 学習の計算量の目安                      | `none`、`low`、`medium`、`high`。学習不要なら `none`（境界は「計算量の段階」）                                         |
| `hardware`                        | CPU/GPU の対応と variant           | 下記                                                                                            |
| `stochasticity`                   | 乱数の扱い                          | `deterministic`、`seeded`、`stochastic`                                                         |
| `confidence_support`              | 確信度を出せるか                       | 真偽値                                                                                           |
| `checkpoint_support`              | checkpoint の対応                 | `supported` と `format`。対応時のみ `format` を文字列で書く                                                 |
| `io_contract`                     | 入出力の契約                         | `input` と `output` の文字列                                                                       |
| `strengths` / `failure_modes`     | 強みと失敗しやすい場面                    | 文字列の配列（空可）                                                                                    |
| `source`                          | 出典                             | `project` と `reference` の文字列                                                                  |
| `license`                         | ライセンス                          | 空でない文字列。OSS 部分は `Apache-2.0`（[LICENSING](../../LICENSING.md)）                                 |
| `experiment_evidence`             | 実験の根拠                          | `id` と `summary` を持つ配列（空可）                                                                    |
| `compatible_adapter_capabilities` | 対応する Game Adapter の capability | 重複なしの文字列1件以上                                                                                  |
| `cross_game_review`               | ゲーム横断の確認                       | `status`（`not_reviewed`、`in_review`、`reviewed`）と `reviewed_games`                             |

### hardware

- `cpu_supported`、`gpu_supported`、`gpu_required` は真偽値です。CPU も GPU も対応しない手法は書けません。`gpu_required` が true のときは `gpu_supported` も true にします。
- `variants` は1件以上の配列です。各 variant は `name`、`device`（`cpu` または `gpu`）、`size_class`（`light` または `heavy`）を持ちます。`device` は、対応する `cpu_supported` または `gpu_supported` が true の種類だけを書けます。
- `name` は `device_size_class` の形で、`cpu_light`、`cpu_heavy`、`gpu_light`、`gpu_heavy` の4通りだけです。同じ `device` と `size_class` の組は1つの manifest に1回だけ書きます（TM114）。

### cross_game_review

- `reviewed` のときは、`reviewed_games` に `applicable_games` の範囲で1件以上を書きます。
- `reviewed` 以外では `reviewed_games` を空にします。

### 計算量の段階

`inference_cost` と `training_cost` は、既定の設定で数えた回数から次の段階で決めます。回数は環境（CPU・GPU の速さ）に依らない数です。

| 項目 | 回数の数え方 | low | medium | high |
| --- | --- | --- | --- | --- |
| `inference_cost` | 1手に行う局面評価の回数 | 10 以下 | 10 超〜10,000 以下 | 10,000 超 |
| `training_cost` | 学習で行う局面評価の回数（学習データ生成を含む） | 1,000,000 以下 | 1,000,000 超〜1,000,000,000 以下 | 1,000,000,000 超 |

- 上限の値は初期値です（#209）。見直す時は `tools/technique_manifest/technique_manifest.py` の `COST_TIER_LIMITS` と、この表と、試験の期待値を同じ作業で直します。
- manifest は回数を持たないため、検査器は段階の値の範囲だけを確かめます。段階そのものは `cost_tier(kind, count)` が回数から決めます（試験で境界を確かめます）。
- `training_cost` が `none` なのは学習が不要な手法だけです（TM111）。

## 検査

`tools/technique_manifest/technique_manifest.py` が次の検査を行います。

| 検査コード       | 内容                                                               |
| ----------- | ---------------------------------------------------------------- |
| TM000       | JSON として読めない                                                     |
| TM001       | ルートがオブジェクトでない                                                    |
| TM101〜TM127 | 上の表と hardware、cross_game_review の規則に違反する（未知の項目は TM126、欠落は TM127） |

- 未知の項目は拒否します。そのため、`checkpoint_id` などの具体的な checkpoint を手法の manifest に書くと TM126 になります。
- 学習の要否と `training_cost` の整合（TM111）、`hardware` の CPU/GPU 対応と variant の整合（TM113、TM114）も検査します。

機械可読な schema は `models/schemas/technique_manifest_v1.schema.json`（JSON Schema 2020-12）です。検査の正本は上の検査コードを持つ検査器で、schema は同じ規則の写しです。`tests/technique_manifest_test.py` が、schema の必須項目と列挙値を検査器の定数と比べて一致を確かめます（#209）。

```bash
python3 tools/technique_manifest/technique_manifest.py --examples
python3 tools/technique_manifest/technique_manifest.py path/to/manifest.json
python3 -I tests/technique_manifest_test.py
```

## 例の manifest

`models/examples/technique_manifests/` に次の例を置きます。

- `alpha_beta_search.json`: shogi の探索手法。学習なし、CPU のみ。
- `pure_cma_es.json`: shogi の学習手法。学習あり、checkpoint の形式を持つ。
- `flat_monte_carlo.json`: othello、shogi、tetris の確率的な探索手法。CPU と GPU の variant を持つ。

例は実装の対応を示すもので、ゲーム横断の確認は済んでいません（`not_reviewed`）。

## 設定 hash

- manifest 自体は `config_hash` を持ちません。手法の性質の記述であり、実行の設定ではないためです。
- `technique_manifest.py` の `config_hash(config)` は、KADOKA Best の `compute_config_hash` と同じ規則です（[KADOKA_BEST_MANIFEST_V1](KADOKA_BEST_MANIFEST_V1.md)）。キーを UTF-8 byte 列の順に並べ、空白なしの JSON を UTF-8 のまま SHA-256 にし、`sha256:` と小文字16進数64桁で表します。
- hash の対象は実行の設定だけです。`strengths` などの説明文は含めないため、文章を直しても個体の ID は変わりません。
- AI Pool への変換で使う設定は、C++ の入力に合わせて、文字列のキーと値の平らな dict に限ります。

## AI Pool への変換

AI Pool の登録情報は、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md) の `Participant` です。`to_participant()` が作り、`serialize_registry()` が `kadoka.participant_registry.v1` の文書にします。

| Participant の項目            | 値の作り方                                                                                |
| -------------------------- | ------------------------------------------------------------------------------------ |
| `kind`                     | 呼び出し側が指定します。manifest から推測しません                                                        |
| `family`                   | `technique_id`                                                                       |
| `layer`                    | manifest の `layer`。`any` の場合は呼び出し側の指定が必須です                                           |
| `model_id`、`model_version` | `training_required` が true なら checkpoint の ID と版、false なら `technique_id` と `version` |
| `search_config_hash`       | 探索の設定に `technique_id` と `technique_version` を加えた dict の hash                         |
| `orchestrator_config_hash` | orchestrator の設定（未指定は空の dict）の hash                                                  |
| `time_control_config_hash` | 時間制御の設定（未指定は空の dict）の hash                                                           |
| `id`                       | 上の8項目の dict の hash（C++ の `participant_id` と同じ値）                                      |

- checkpoint を使う個体では `model_id` が checkpoint になります。手法の版の違いが ID に残るように、探索の設定へ手法の ID と版を加えます。
- 学習が不要な手法に checkpoint を指定した場合と、学習が必要な手法で省略した場合は拒否します。
- C++ との一致は `tests/fixtures/technique_participant_registry_v1.tsv` で確かめます。Python の試験が同じ byte 列を作り、`kadoka_participant_registry_test` がそれを復元して再直列化します。

## 判断と退けた案

- 未知の項目を許す案は退けました。`checkpoint_id` などが手法の manifest に混ざるのを防ぐためです（入れ子の `hardware` と `variants` も同じです）。
- 手法の manifest に checkpoint の ID や保存場所を持つ案は退けました。checkpoint は Preset 側と checkpoint 側で扱います。
- `information_type` に組み合わせの値（例: `imperfect_stochastic`）を足す案は退けました。組み合わせが増えるうえ、確率的な乱数は `stochasticity` の項目で既に表すためです。#205 の3値を変えません。
- `variant` の `name` を自由な文字列にする案は退けました。`device` と `size_class` と食い違うと AI Pool への照合が曖昧になるためです。名前は `device_size_class` に固定します。
- 数値のコスト（FLOPs、実行時間）を持つ案は退けました。環境に依存するため、環境に依らない回数（局面評価の回数）を段階の基準にします。段階の上限は初期値です（#209）。
- 段階を回数ではなく「軽い・重い」の言葉で定める案は退けました。ゲームや手法ごとに基準が変わり、比較できないためです。
- 対象ゲームを実装済みの3ゲームに限る案は退けました。#205 が Chess と Mahjong を対象にしているためです。
- `role` を5種類に限る案は退けました。#205 の一覧（value、q、router、orchestrator）を表せないためです。名前は既存の `ComponentRole` に合わせて `evaluator` を `evaluation`、`trainer` を `training_method` と書きます。
- manifest 全体を個体の hash にする案は退けました。説明文の修正で ID が変わるためです。
- `Participant` に manifest の hash の項目を足す案は退けました。保存形式 v1 の列が変わるためです。
- 変換を C++ に実装する案は退けました。manifest の検査器が Python にあり、C++ に検査を重ねると規則が2か所になるためです。C++ との一致は共有の fixture で確かめます。
- #208 の探索制限の型を待つ案は退けました。変換は設定を文字列の dict として受け取るため、型が決まっていなくても動きます。

## 制限

- `information_type` は1つだけ指定します。不完全情報と確率の両方を持つ手法は、主な性質を選びます。
- schema では `reviewed_games` が `applicable_games` の範囲にあることを写せません。検査器だけが確かめます。
- JSON Schema の検証器による自動検証は、依存の追加を伴うため導入していません。試験は必須項目、列挙値、条件規則の存在を比べます。
- 例の manifest はゲーム横断の確認が済んでいません（`not_reviewed`）。

## 関連

- [Preset と公式 AI の契約](PRESET_CONTRACT_V1.md)
- [Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md)
- [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)
- [AIモデルメタデータ（要約）](../specifications/AI_MODEL_METADATA.md)
