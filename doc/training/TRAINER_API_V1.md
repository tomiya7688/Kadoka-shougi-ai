# 学習器の共通 Trainer I/F と TrainingConfig（v1）

- 目的: 学習方式を差し替え可能にする Trainer 境界（train・evaluate・checkpoint hook）と、学習設定 `TrainingConfig` を定めます。Issue #43 の実装範囲です。
- 状態: 実装済み（テスト付き、CMake に登録済み）
- 最終確認日: 2026-12-24
- 親ページ: [学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

学習器は `Trainer` という共通インターフェースで扱います。`train` は訓練データと検証データで学習し、epoch ごとの進捗とチェックポイントを任意の hook（コールバック）へ渡します。`evaluate` は与えたデータで正解率を計算し、学習の状態を変えません。`TrainingConfig` は seed・epoch 数・チェックポイント間隔を持ちます。参照実装 `ReferenceTrainer` は、API の結線を確かめるための小さく決定的な基準です。実用的な学習手法は、この I/F を実装して差し替えます。

## 目的と範囲

- 対象: `Trainer` の I/F、`TrainingConfig` と検査、進捗・チェックポイントの hook、参照実装 `ReferenceTrainer`、不正入力の拒否。
- 対象外: 個別の高度な学習手法、GPU、大規模データ、学習率の自動調整。これらは後続の学習器で扱います。

## 公開する型と関数

`tools/trainer/include/kadoka/training/trainer.hpp` の名前空間 `kadoka::shogi::training` に次を置きます。

| 名前 | 役割 |
| ---- | ---- |
| `TrainingExample` | 入力（`input`）と正解（`target`）の組 |
| `TrainingConfig` | `seed`・`epochs`（既定1）・`checkpoint_interval_epochs`（既定1） |
| `EvaluationMetrics` | 件数（`samples`）・正解数（`correct`）・正解率（`accuracy`） |
| `TrainingProgress` | 完了した epoch（`epoch`）と、訓練・検証の指標 |
| `TrainerCheckpoint` | 実装 ID（`trainer_id`）・epoch・保存内容の文字列（`payload`） |
| `TrainerCallbacks` | `on_progress`・`on_checkpoint` の hook（空なら何もしない） |
| `TrainingResult` | epoch ごとの進捗の履歴（`history`） |
| `Trainer` | 抽象基底。`id`・`train`・`evaluate` を定める |
| `serialize_training_config` | 設定を安定した文字列にする（学習設定の識別に使う） |
| `ReferenceTrainer` | `Trainer` の参照実装 |

## 設定の検査

- `epochs` が 0 のときは拒否します。
- `checkpoint_interval_epochs` が 0 のときは拒否します。
- 拒否は `std::invalid_argument` で報告します。

## hook の規則

- `on_progress` は epoch が完了するたびに、その epoch の `TrainingProgress` を渡します。
- `on_checkpoint` は `checkpoint_interval_epochs` の倍数の epoch ごとに呼びます。最後の epoch では、間隔によらず必ず呼びます。
- hook の中で例外が出た場合は、そのまま呼び出し元へ伝えます。握りつぶしません。

## 参照実装 ReferenceTrainer

- 各入力に対して、最も多く現れた正解を覚えます。同数のときは辞書順で小さい正解を選びます。
- 正解率は、覚えた正解と一致した件数から計算します。
- checkpoint は、覚えた件数の JSON 文字列として `serialize_checkpoint` で得られます。
- この参照実装は、API の結線と契約テストのためのものです。将棋の強さを表すものではありません。

## 設計判断

- `evaluate` を `const` にし、評価で学習の状態が変わらないことを型で示します。
- hook を `std::function` の既定値（空）で任意にし、hook を使わない呼び出しを簡単にします。
- 学習手法の差し替えは I/F の実装で行い、データの解析や分割の処理は変えません。

## 他の Trainer との関係

`kadoka_shogi_reference_trainer`（[REFERENCE_TRAINER_V1.md](REFERENCE_TRAINER_V1.md)、名前空間 `kadoka::training`）は、線形モデルの確率的勾配降下と checkpoint 再開を扱う別の系統です。本書の `Trainer` とは名前空間と I/F が異なります。両者の統合は未決で、後続の作業で決めます。

## テスト

`trainer_api_test` は、`serialize_training_config` の内容、epoch 0・チェックポイント間隔 0・空の訓練データ・空の入力の拒否、進捗 hook の回数、チェックポイント hook の回数と順序（間隔と最終 epoch）、hook の例外の伝播、`ReferenceTrainer` の正解率と同数時の辞書順の選択、checkpoint の内容を確認します。CTest の名前は `trainer_api_test` です。テストは `-UNDEBUG` で作り、`assert` が Release でも有効なようにします。

## 未実装

- 高度な学習手法（後続の Issue で扱います）。
- 2つの Trainer 系統の統合（上記）。
