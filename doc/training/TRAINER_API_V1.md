# 学習器の共通 Trainer I/F と TrainingConfig（v1）

- 目的: 学習方式を差し替え可能にする Trainer 境界（train・evaluate・checkpoint hook）と、学習設定 `TrainingConfig` を定めます。Issue #43 の実装範囲です。
- 状態: 一部実装（Trainer I/F・参照実装・既存 LinearSgdTrainer への接続まで。実学習との統合は未実装、依存先は後述）
- 最終確認日: 2026-12-25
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
| `LinearSgdAdapter` | `Trainer` を既存の `kadoka::training::LinearSgdTrainer` へ接続するアダプタ（`tools/trainer/include/kadoka/training/linear_sgd_adapter.hpp`） |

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

## 他の Trainer との関係と統合方針

`kadoka_shogi_reference_trainer`（[REFERENCE_TRAINER_V1.md](REFERENCE_TRAINER_V1.md)、名前空間 `kadoka::training`）の `LinearSgdTrainer` は、線形モデルの確率的勾配降下と checkpoint 再開を扱う別の系統です。名前空間・I/F（`train_epoch` / `predict` / `save_state` / `restore_state`）が本書の `Trainer` と異なります。

統合方針（Issue #43 の既定の決定）:

- `LinearSgdTrainer` は変えずに残します。`user_model_e2e` などの既存の利用者は、そのまま動きます。
- 本書の `Trainer` I/F を共通契約とし、`LinearSgdAdapter` がそれを `LinearSgdTrainer` へ接続します。
- 入力の形式: `TrainingExample::input` はカンマ区切りの特徴量（例: `0.5,1.25,-2`）、`target` は10進数です。空や数値でない値は `invalid_argument` で拒否します。
- 設定の写し方: `seed` は `ReferenceTrainerConfig::seed` へ、`TrainingConfig` の検査済み文字列は `config_hash` へ入れます。特徴量の数は学習データの1件目に合わせ、全件が一致しなければ拒否します。
- 正解の判定: 回帰の値なので、`|予測 - 目標| <= tolerance` のときを正解とします。
- checkpoint の `payload` は、epoch・step・設定の識別子・dataset 版・指標（loss）・重み（16進数）を含む JSON 文字列です。

### 仮の値（Issue #43）

| 名前 | 既定値 | 扱い |
| ---- | ------ | ---- |
| `LinearSgdAdapter::kDefaultLearningRate` | 0.01 | 仮の値（#43）。学習率の範囲と調整は後続で決めます。 |
| `LinearSgdAdapter::kDefaultTolerance` | 0.5 | 仮の値（#43）。評価指標の正式な定義が決まるまでの値です。 |
| `kDatasetVersion`（`kadoka.shogi_adapter.v1`） | 固定の文字列 | 仮の値（#43）。dataset 版の管理方式が決まるまでの値です。 |

### 退けた案

- `LinearSgdTrainer` を本書の `Trainer` へ書き換える案: 既存の `user_model_e2e` と `reference_trainer_test` の変更が大きく、既存の利用者を壊すため退けました。
- 2つの I/F を名前空間ごと統合する案: 同じ名前（`TrainingExample`・`Trainer`）の衝突を解くための移動が大きく、Issue #43 の範囲を超えるため退けました。
- 2系統を並存させたまま決めない案: 利用者がどちらを使うか分からない状態が続くため退けました。

## テスト

`trainer_api_test` は、`serialize_training_config` の内容、epoch 0・チェックポイント間隔 0・空の訓練データ・空の入力の拒否、進捗 hook の回数、チェックポイント hook の回数と順序（間隔と最終 epoch）、hook の例外の伝播、`ReferenceTrainer` の正解率と同数時の辞書順の選択、checkpoint の内容を確認します。

`LinearSgdAdapter` については、学習前の評価の拒否、進捗と checkpoint の回数（間隔2・4 epoch）、同じ設定での checkpoint の一致（決定性）、数値でない入力・特徴量の数の不一致・epoch 0・学習率 0 の拒否を確認します。CTest の名前は `trainer_api_test` です。テストは `-UNDEBUG` で作り、`assert` が Release でも有効なようにします。

## 未実装（依存先）

次は依存先があるため未実装です。依存先の完了後に、本書を更新して実装します。

- 学習の実行（runner 未着）: 学習を重い計算として走らせる実行器 `tools/heavy_job/run_heavy_slot.sh` は main に入っていないため、本 Issue では実学習を実行していません。依存先: runner の main への取り込み（#43 の完了後に実学習で確かめる）。
- 学習基盤（#66）と実行器による実学習（dataset の読込から学習・評価までの結線）。依存先: #66。
- 学習率の範囲・既定値・調整（仮の値は上記の表）。依存先: #66 の学習基盤。
- 評価指標の正式な定義（正解判定の許容誤差の決め方）。依存先: 評価方式の決定。
- 個別の高度な学習手法（後続の Issue で扱います）。
