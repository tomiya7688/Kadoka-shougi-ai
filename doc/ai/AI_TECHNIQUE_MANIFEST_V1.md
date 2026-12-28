# AI Technique Manifest v1

- 目的: AI 手法をゲーム横断で検索・比較・移植するための manifest の形式と検査を定めます。
- 状態: 一部実装済み（Issue #209）。schema、検査、例の manifest、設定 hash の純粋ロジック（`config_hash`）に加え、AI Pool（`ParticipantRegistry`）の登録情報への変換を実装済みです。探索設定などの中身の項目は未定義（依存: #208）です。
- 最終確認日: 2026-12-28

> 要約: `kadoka.technique_manifest.v1` は、手法（technique）の性質を記録する JSON です。手法の具体的な checkpoint は manifest に含めず、参照として別に扱います。ライセンス・出典、CPU/GPU と light/heavy の variant、対応する Game Adapter capabilities を宣言します。検査は `tools/technique_manifest/technique_manifest.py` が行います。

この文書の日本語版が正本です。

## 目的と境界

- 手法は、ゲームや学習済みの重みに依らない性質（対象ゲーム、情報の種類、学習の要否、コスト、必要な入出力）で表します。
- 具体的な checkpoint（学習済みの重み、その版、その保存場所）は手法の manifest に含めません。checkpoint は、Preset manifest（[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)）と checkpoint 側の記録で扱います。manifest の `checkpoint_support` は、対応する形式の有無だけを示します。
- 手法の manifest は、対局の組み合わせ（League）を決めません。AI Pool の登録情報は、下の「AI Pool への変換」で実行時の指定を加えて作ります。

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

| 項目                                | 意味                             | 値の範囲                                                              |
| --------------------------------- | ------------------------------ | ----------------------------------------------------------------- |
| `format`                          | 形式の名前                          | 固定値 `kadoka.technique_manifest.v1`                                |
| `technique_id`                    | 手法の安定した識別子                     | 小文字で始まり、小文字・数字・`_` だけ                                             |
| `version`                         | 手法の版                           | `MAJOR.MINOR.PATCH`                                               |
| `applicable_games`                | 対象ゲーム                          | `othello`、`shogi`、`tetris` の重複なし1件以上                              |
| `information_type`                | 情報の種類                          | `perfect`、`imperfect`、`stochastic`                                |
| `role`                            | 手法の役割                          | `evaluation`、`search`、`policy`、`training_method`、`hybrid`         |
| `layer`                           | 適用する層                          | `raw`、`integrated`、`full`、`any`                                   |
| `training_required`               | 学習が必要か                         | 真偽値                                                               |
| `inference_cost`                  | 推論の計算量の目安                      | `low`、`medium`、`high`                                             |
| `training_cost`                   | 学習の計算量の目安                      | `none`、`low`、`medium`、`high`。学習不要なら `none`                        |
| `hardware`                        | CPU/GPU の対応と variant           | 下記                                                                |
| `stochasticity`                   | 乱数の扱い                          | `deterministic`、`seeded`、`stochastic`                             |
| `confidence_support`              | 確信度を出せるか                       | 真偽値                                                               |
| `checkpoint_support`              | checkpoint の対応                 | `supported` と `format`。対応時のみ `format` を文字列で書く                     |
| `io_contract`                     | 入出力の契約                         | `input` と `output` の文字列                                           |
| `strengths` / `failure_modes`     | 強みと失敗しやすい場面                    | 文字列の配列（空可）                                                        |
| `source`                          | 出典                             | `project` と `reference` の文字列                                      |
| `license`                         | ライセンス                          | 空でない文字列。OSS 部分は `Apache-2.0`（[LICENSING](../../LICENSING.md)） |
| `experiment_evidence`             | 実験の根拠                          | `id` と `summary` を持つ配列（空可）                                        |
| `compatible_adapter_capabilities` | 対応する Game Adapter の capability | 重複なしの文字列1件以上                                                      |
| `cross_game_review`               | ゲーム横断の確認                       | `status`（`not_reviewed`、`in_review`、`reviewed`）と `reviewed_games` |

### hardware

- `cpu_supported`、`gpu_supported`、`gpu_required` は真偽値です。CPU も GPU も対応しない手法は書けません。`gpu_required` が true のときは `gpu_supported` も true にします。
- `variants` は1件以上の配列です。各 variant は `name`、`device`（`cpu` または `gpu`）、`size_class`（`light` または `heavy`）を持ちます。`device` は、対応する `cpu_supported` または `gpu_supported` が true の種類だけを書けます。

### cross_game_review

- `reviewed` のときは、`reviewed_games` に `applicable_games` の範囲で1件以上を書きます。
- `reviewed` 以外では `reviewed_games` を空にします。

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

## 作業の経緯と判断

### 作業の枝

- 候補: Issue #209 の枝は `claude/ai-issue-209-cont-i209`、`claude/ai-issue-209-w209n-1798025435`、`claude/ai-issue-209-w24-1797998133`、`claude/ai-issue-209-w47-1798020392` の4件です。
- 選択: `claude/ai-issue-209-cont-i209` を選びました。最新の commit（dd481fe）が `w209n` と同じで、継続用の枝名だからです。w24 と w47 は、より古い commit（1797998464、1798020593）の枝です。
- 取り込み: origin/main（dba1fba）は、選んだ枝の祖先に含まれていました。そのため merge の commit は作りませんでした。
- 注: `grep 209` で枝を絞ると他の Issue の枝（#204 の `w209n` など）も入るため、候補は Issue #209 の枝だけにしました。

### 既定値（仮の値）

- `format` の値 `kadoka.technique_manifest.v1` は v1 の名前です。#209
- `role` の値 `evaluation`、`search`、`policy`、`training_method`、`hybrid` は v1 の初期の一覧です。#209
- `training_cost` の段階 `none`、`low`、`medium`、`high` は計算量の目安です。実測の値（FLOPs など）は環境に依存するため、v1 では使いません。#209
- `inference_cost` の段階 `low`、`medium`、`high` は、`training_cost` と同じ目安です。#209
- `cross_game_review.status` の既定値は `not_reviewed` です。例の manifest も、ゲーム横断の確認は済んでいません。#209
- `hardware.variants` の名前（例: `cpu_light`、`gpu_heavy`）と `size_class`（`light`、`heavy`）は、例を示すための名前です。#209
- `license` の既定値の例は `Apache-2.0` です。LICENSING.md で、手法の部品は Apache-2.0 と定めているためです。#209

### 退けた案

- 未知の項目を許す案: 退けました。`checkpoint_id` などが手法の manifest に混ざるのを防ぐため、TM126 で拒否します。
- 手法の manifest に checkpoint の ID や保存場所を持つ案: 退けました。checkpoint は Preset 側と checkpoint 側で扱います（[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)）。
- 数値のコストを持つ案: 退けました。上の理由で、v1 では段階の目安にします。
- 例の `license` を `MIT` と書く案: 退けました。前の版の例はこの値でしたが、LICENSING.md の OSS 部分（Apache-2.0）と一致しないため直しました。

## 設定 hash

- `tools/technique_manifest/technique_manifest.py` の `config_hash(config)` は、設定の dict を KADOKA Best の `config_hash` と同じ規則で hash にします（[KADOKA_BEST_MANIFEST_V1](KADOKA_BEST_MANIFEST_V1.md)）。キーを UTF-8 byte 列の順に並べ、空白なしの JSON を SHA-256 にし、`sha256:` と小文字16進数64桁で表します。#209
- 非 ASCII の文字は `\u` で書き換えず、UTF-8 のまま hash に入れます。この点は KADOKA Best の文書に書かれていないため、#209 の既定値です。
- 手法の設定の中身（どの項目を hash に入れるか）は、#208 の DecisionLimits 規則で決めます。`config_hash` は汎用の dict だけを扱い、中身には依存しません。

## AI Pool への変換

AI Pool は `ParticipantRegistry` です（[PARTICIPANT_REGISTRY_V1](PARTICIPANT_REGISTRY_V1.md)）。`to_participant` が manifest と実行時の指定から登録情報を作り、`serialize_participants` が `kadoka.participant_registry.v1` の文書にします。C++ の `deserialize_registry` は、個体 ID を再計算したうえでこの文書を読み込みます。

| Participant の項目             | 値の作り方                                                                        |
| -------------------------- | ---------------------------------------------------------------------------- |
| `kind`                     | 呼び出し側が指定します。                                                                 |
| `family`                   | `technique_id` です。                                                            |
| `layer`                    | manifest の `layer` です。`any` の場合は呼び出し側が指定します。                                    |
| `model_id`、`model_version` | checkpoint 対応の手法は呼び出し側が指定します（必須）。非対応の手法は `technique_id` と `version` です（指定は不可）。     |
| `search_config_hash`       | `search_config` に `game`、`technique_id`、`technique_version`、`variant` を加えた hash です。 |
| `orchestrator_config_hash` | `orchestrator_config` の hash です（省略時は空の設定）。                                      |
| `time_control_config_hash` | `time_control_config` の hash です（省略時は空の設定）。                                      |
| `id`                       | 上の8項目の hash です（Registry と同じ規則）。                                                |

- `game` は `applicable_games` の1件、`variant` は `hardware.variants` の `name` の1件を指定します。
- 設定は、KADOKA Best の `config` と同じく文字列から文字列の dict です。
- 違反は `ValueError` にします。

```python
participant = to_participant(manifest, game="shogi", variant="cpu_light", kind="classical", layer="full")
document = serialize_participants([participant])
```

### 比べた案

| 案                                               | 判断                                                                        |
| ----------------------------------------------- | ------------------------------------------------------------------------- |
| 変換結果を `ParticipantRegistry` の保存形式にする             | 採用しました。既存の AI Pool が ID を検査して読み込めるため、接続の口が増えません。                            |
| 新しい登録形式（TechniqueRegistration）を定義する              | 退けました。AI Pool の登録情報が二重になります。                                               |
| C++ に変換器を作る                                     | 退けました。manifest の検査の正本が Python のため、検査が二重になります。                                |
| `kind` を `training_required` から推定する              | 退けました。学習の要否は古典・外部・実験の系統を表しません。                                              |
| 手法の版、ゲーム、variant を ID に入れない                     | 退けました。同じ checkpoint を使う別の版が同じ ID になります。                                      |

## 未実装

- 探索・orchestrator・時間制御の設定に入れる項目（DecisionLimits など）は未定義です（依存: #208）。変換は、呼び出し側が渡す dict をそのまま hash にします。
- `role` の値は v1 の初期の一覧です。手法の追加に応じて見直します。#209

## 仕様不足（#209）

### 実装範囲（#209 の完了条件）

- schema: `models/schemas/technique_manifest_v1.schema.json` を作りました。値の列挙と型は、上の形式の表だけから写しました。項目どうしの規則（学習の要否と `training_cost`、`hardware` の CPU/GPU 対応と variant の device、`checkpoint_support` の format、`cross_game_review` の status と reviewed_games の件数）は、allOf・anyOf の if/then で写しました（検査コード TM111、TM113、TM114、TM117、TM124 に当たります）。
- validation: `tools/technique_manifest/technique_manifest.py` の検査器（TM000〜TM127）が正本です。
- example: `models/examples/technique_manifests/` の3件（alpha_beta_search、pure_cma_es、flat_monte_carlo）です。
- 試験: `tests/technique_manifest_test.py`（26件）が、例の有効性、検査コードごとの拒否、schema と検査器の列挙値の一致、schema の条件規則の存在、設定 hash、AI Pool への変換を確かめます。`technique_participant_registry_test` は、変換結果の fixture を C++ の Registry で読み込みます。

### 残り（未完了）

- 設定に入れる項目は未定義です（依存: #208）。Issue 本文の「#4 AI Pool」は、現在の番号では構成 manifest（closed）を指すため、実装済みの `ParticipantRegistry` を変換先にしました。
- schema では、`cross_game_review.reviewed_games` が `applicable_games` の範囲にあることを写せません（兄弟の項目を参照できないため）。この規則は検査器（TM124）だけが確かめます。
- JSON Schema の検証器による自動検証は、依存の追加を伴うため未導入です。schema と検査器の判定が一致することは、一時的な照合（jsonschema で例と違反の例を比べた試験）で確かめました。その照合はリポジトリには含めていません。
- 手法の `training_cost` と `inference_cost` の段階（low、medium、high）の境界値が未定です。v1 では段階の目安だけを使い、数値の基準（FLOPs や実行時間）は定めていません。境界値は、実測の計測方法が決まった後に #209 で定めます。
- 例の manifest が使う `variants` の名前（`cpu_light`、`gpu_heavy` など）の命名規則が未定です。v1 では例の名前をそのまま使います。

## 関連

- [Preset と公式 AI の契約](PRESET_CONTRACT_V1.md)
- [Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md)
- [競技個体Registry v1](PARTICIPANT_REGISTRY_V1.md)
- [AIモデルメタデータ（要約）](../specifications/AI_MODEL_METADATA.md)
