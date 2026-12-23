# AI Technique Manifest v1

- 目的: AI 手法をゲーム横断で検索・比較・移植するための manifest の形式と検査を定めます。
- 状態: 一部実装済み（Issue #209）。schema、検査、例の manifest を実装済みです。AI Pool（Issue #4）の登録情報への変換は未実装（依存: #4）です。
- 最終確認日: 2026-12-23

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
  "license": "MIT",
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
| `license`                         | ライセンス                          | 空でない文字列                                                           |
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

```bash
python3 tools/technique_manifest/technique_manifest.py --examples
python3 tools/technique_manifest/technique_manifest.py path/to/manifest.json
```

## 例の manifest

`models/examples/technique_manifests/` に次の例を置きます。

- `alpha_beta_search.json`: shogi の探索手法。学習なし、CPU のみ。
- `pure_cma_es.json`: shogi の学習手法。学習あり、checkpoint の形式を持つ。
- `flat_monte_carlo.json`: othello、shogi、tetris の確率的な探索手法。CPU と GPU の variant を持つ。

例は実装の対応を示すもので、ゲーム横断の確認は済んでいません（`not_reviewed`）。

## 未実装

- AI Pool（Issue #4）の登録情報への変換は未実装（依存: #4）です。#4 の登録項目が決まった後に、manifest から登録情報を作る変換を追加します。
- `role` の値は v1 の初期の一覧です。手法の追加に応じて見直します。

## 関連

- [Preset と公式 AI の契約](PRESET_CONTRACT_V1.md)
- [Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md)
- [AIモデルメタデータ（要約）](../specifications/AI_MODEL_METADATA.md)
