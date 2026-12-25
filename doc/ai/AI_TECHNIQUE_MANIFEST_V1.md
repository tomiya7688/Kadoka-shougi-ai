# AI Technique Manifest v1

- 目的: AI 手法をゲーム横断で検索・比較・移植するための manifest の形式と検査を定めます。
- 状態: 一部実装済み（Issue #209）。schema、検査、例の manifest、設定 hash の純粋ロジック（`config_hash`）を実装済みです。AI Pool の登録情報（TechniqueRegistration）への変換は、#205 の形式の manifest について実装済みです。本書の形式（`kadoka.technique_manifest.v1`）からの変換は未実装です（仕様不足の節を参照）。
- 最終確認日: 2026-12-25

> 要約: `kadoka.technique_manifest.v1` は、手法（technique）の性質を記録する JSON です。手法の具体的な checkpoint は manifest に含めず、参照として別に扱います。ライセンス・出典、CPU/GPU と light/heavy の variant、対応する Game Adapter capabilities を宣言します。検査は `tools/technique_manifest/technique_manifest.py` が行います。

この文書の日本語版が正本です。

## 目的と境界

- 手法は、ゲームや学習済みの重みに依らない性質（対象ゲーム、情報の種類、学習の要否、コスト、必要な入出力）で表します。
- 具体的な checkpoint（学習済みの重み、その版、その保存場所）は手法の manifest に含めません。checkpoint は、Preset manifest（[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)）と checkpoint 側の記録で扱います。manifest の `checkpoint_support` は、対応する形式の有無だけを示します。
- 手法の manifest は、AI Pool への登録（#4）や対局の組み合わせ（League）を決めません。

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
- AI Pool（#4）の登録情報への変換を今回実装する案: 退けました。AI Pool の登録項目と #208 の DecisionLimits 規則が決まっていないため、依存先が未実装です。

## 設定 hash

- `tools/technique_manifest/technique_manifest.py` の `config_hash(config)` は、設定の dict を KADOKA Best の `config_hash` と同じ規則で hash にします（[KADOKA_BEST_MANIFEST_V1](KADOKA_BEST_MANIFEST_V1.md)）。キーを UTF-8 byte 列の順に並べ、空白なしの JSON を SHA-256 にし、`sha256:` と小文字16進数64桁で表します。#209
- 非 ASCII の文字は `\u` で書き換えず、UTF-8 のまま hash に入れます。この点は KADOKA Best の文書に書かれていないため、#209 の既定値です。
- 手法の設定の中身（どの項目を hash に入れるか）は、#208 の「決定: DecisionLimits の規則」に従います（下の「登録情報への変換」を参照）。`config_hash` は汎用の dict だけを扱い、中身には依存しません。

## 登録情報への変換

`tools/ai_technique/manifest_registration.py` の `to_registration` は、#205 の形式の manifest（`doc/ai/schemas/ai_technique_manifest_v1.schema.json`、[カタログ](AI_TECHNIQUE_CATALOG_V1.md) の 4.10）と、登録する個体の設定から、C++ の `TechniqueRegistration` のフィールドと同じ名前の dict を作ります。#209

hash の規則は #208 の設計書（`doc/ai/GAME_AI_CONTRACT_V1.md`）の「決定: DecisionLimits の規則」です。この節は枝 `claude/ai-issue-208-w500-1798183998`（commit 9cd4fb1）で決定しました。

| 項目                          | 入力                                      |
| --------------------------- | --------------------------------------- |
| `search_config_hash`        | 制限のキーと、手法の設定（`technique_config`）          |
| `time_control_config_hash`  | 制限のキーだけ                                 |
| `orchestrator_config_hash`  | orchestrator の設定。なければ空 map               |
| 制限のキー                       | `limits.time_limit_ms`、`limits.node_limit`、`limits.depth_limit`。未指定は入れません |
| `technique_class`           | 呼び出し側が指定します。学習の個体は `learning`、それ以外は `pure` か `reference` |
| `checkpoint_id`、`checkpoint_version` | 学習の個体だけが持ちます                             |

- 設定の値は文字列だけです。制限は 0 以上の整数だけを受け付けます。
- 試験は `tests/ai_technique_manifest_registration_test.py` です。`kadoka_technique_registration_test` は、C++ の `compute_config_hash` が決定の例と同じ値になることを確かめます。

## 未実装

- 本書の形式（`kadoka.technique_manifest.v1`）から AI Pool の登録情報（TechniqueRegistration）への変換は未実装です。理由は下の「仕様不足（#209）」に書きます。
- `role` の値は v1 の初期の一覧です。手法の追加に応じて見直します。#209

## 仕様不足（#209）

### 実装範囲（#209 の完了条件）

- schema: `models/schemas/technique_manifest_v1.schema.json` を作りました。値の列挙と型は、上の形式の表だけから写しました。項目どうしの規則（学習の要否と `training_cost`、`hardware` の CPU/GPU 対応と variant の device、`checkpoint_support` の format、`cross_game_review` の status と reviewed_games の件数）は、allOf・anyOf の if/then で写しました（検査コード TM111、TM113、TM114、TM117、TM124 に当たります）。
- validation: `tools/technique_manifest/technique_manifest.py` の検査器（TM000〜TM127）が正本です。
- example: `models/examples/technique_manifests/` の3件（alpha_beta_search、pure_cma_es、flat_monte_carlo）です。
- 試験: `tests/technique_manifest_test.py`（23件）が、例の有効性、検査コードごとの拒否、schema と検査器の列挙値の一致、schema の条件規則の存在、設定 hash を確かめます。

### 残り（未完了）

- 登録情報（TechniqueRegistration）への変換は部分完了です。#205 の形式の manifest からの変換は上の「登録情報への変換」のとおり実装しました。次は残ります。
  - 本書の形式からの変換: #205 の登録は `family.technique@version` の識別子、学習の個体の区別（`kind`）、checkpoint 対応の項目を使います。本書の形式は `technique_id` に family がなく、`kind` もありません。family を `role` などから推測して埋めることはしません。
  - 2つの manifest の形式の統一: #205 の形式（`doc/ai/schemas/`）と本書の形式（`models/schemas/`）は項目が一致しません。どちらを正とするかは未決です。
  - Pure と Reference の区別（カタログの 4.11）: 未決のため、変換は導きません。呼び出し側が `technique_class` を指定します。
  - `layer` が `any` の manifest は登録できません。共通 Pool の層は raw・integrated・full だけです。
  - Reference の checkpoint: C++ の `to_participant` は pure・reference の checkpoint を拒否します。変換も同じ規則にしています。学習済みの固定モデルを持つ Reference の扱いは未決です（カタログの 4.11）。
  - #208 の決定の節は、本枝の `GAME_AI_CONTRACT_V1.md` にはまだ取り込んでいません。
- schema では、`cross_game_review.reviewed_games` が `applicable_games` の範囲にあることを写せません（兄弟の項目を参照できないため）。この規則は検査器（TM124）だけが確かめます。
- JSON Schema の検証器による自動検証は、依存の追加を伴うため未導入です。schema と検査器の判定が一致することは、一時的な照合（jsonschema で例と違反の例を比べた試験）で確かめました。その照合はリポジトリには含めていません。
- 手法の `training_cost` と `inference_cost` の段階（low、medium、high）の境界値が未定です。v1 では段階の目安だけを使い、数値の基準（FLOPs や実行時間）は定めていません。境界値は、実測の計測方法が決まった後に #209 で定めます。
- 例の manifest が使う `variants` の名前（`cpu_light`、`gpu_heavy` など）の命名規則が未定です。v1 では例の名前をそのまま使います。

## 関連

- [Preset と公式 AI の契約](PRESET_CONTRACT_V1.md)
- [Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md)
- [AIモデルメタデータ（要約）](../specifications/AI_MODEL_METADATA.md)
