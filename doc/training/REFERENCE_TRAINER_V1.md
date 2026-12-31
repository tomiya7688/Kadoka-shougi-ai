# 学習器の共通インターフェースと reference trainer（v1）

- 目的: 学習器の共通インターフェース（`Trainer`）と、その基準となる線形モデルの確率的勾配降下（reference trainer）の仕様を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）
- 最終確認日: 2026-12-31
- 親ページ: [Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

学習器は、1epoch の学習、予測、再開に必要な状態の保存と復元を行います。共通インターフェース `Trainer` は、この4つの操作を定めます。基準となる実装は `LinearSgdTrainer` です。線形モデル（`bias + 重み・特徴量`）を、1件ずつの確率的勾配降下で学習します。

reference trainer は、大規模な学習を行うものではありません。学習の流れ（データ → 更新 → 保存 → 復元 → 推論）が正しく動くことを、小さく決定的に確かめるための基準です。

## 範囲

- 対象: `Trainer` の共通インターフェース、線形モデルの学習、checkpoint への保存と復元、不正入力の拒否。
- 対象外: GPU、大規模データ、複数の最適化手法、学習率の自動調整。これらは後続の学習器で扱います。

## 決定性

- 入力順は、設定の種（`seed`）から作る乱数で並べ替えます。並べ替えは標準ライブラリの `shuffle` ではなく、Fisher–Yates 法を自前で行います。処理系によって結果が変わらないようにするためです。
- 同じ設定・同じデータ・同じ種なら、結果は完全に一致します。
- 途中で保存して復元しても、続きの結果は中断しなかった場合と一致します。乱数の状態も保存するためです。

## checkpoint への符号化

| フィールド                  | 内容                                     |
| ---------------------- | -------------------------------------- |
| `epoch` / `step`       | 完了した epoch 数と、重み更新の回数                  |
| `weights`              | 切片、重み0、重み1…の順に、各値を8バイトのリトルエンディアンで並べたもの |
| `rng_state`            | 乱数生成器の状態（標準の文字列表現）                     |
| `training_config_hash` | 学習設定の識別子（復元時に一致を確かめる）                  |
| `dataset_version`      | 学習に使った dataset の版                      |
| `metrics`              | 保存時の指標（例: `loss`）                      |

`load_checkpoint` は、形式の破損と学習設定の不一致を拒否します。`restore_state` も識別子を照合し、重みの長さと乱数の形式を検査します。検査が全て通るまで、学習器の状態は変えません。

## 不正入力の扱い

| 入力                                 | 扱い                             |
| ---------------------------------- | ------------------------------ |
| 特徴量の数が0、学習率が正の有限値でない、識別子が空         | `invalid_argument`             |
| 学習データが空、特徴量の数が一致しない、値が有限でない        | `invalid_argument`             |
| 学習が発散して値が有限でなくなった                  | `runtime_error`（学習率を下げるよう案内する） |
| checkpoint の識別子が不一致、重みの長さや乱数の形式が不正 | `runtime_error`                |

## 実装の配置

| ファイル                                                                    | 役割                                 |
| ----------------------------------------------------------------------- | ---------------------------------- |
| `tools/reference_trainer/include/kadoka/training/reference_trainer.hpp` | `Trainer`、`LinearSgdTrainer` などの宣言 |
| `tools/reference_trainer/src/reference_trainer.cpp`                     | 学習、符号化、検査の実装                       |
| `tests/reference_trainer_test.cpp`                                      | 損失の低下、決定性、checkpoint 再開、不正入力の検査    |
| `tools/reference_trainer/smoke/main.cpp`                                | CI の煙試験（`kadoka_training_smoke`）   |

CTest の `reference_trainer_test` で実行します。

## CI の煙試験（Issue #100）

`kadoka_training_smoke` は、同梱の固定データ（`tests/fixtures/training_smoke/tiny_linear.csv`、15行）で学習器を完走させる煙試験です。CPU だけで数秒で終わり、GPU は使いません。

| 段階     | 検査内容                                         |
| ------ | -------------------------------------------- |
| 学習     | 3epoch 学習し、損失が有限で下がること、epoch と step の数が正しいこと |
| 保存と再読込 | checkpoint を保存し、設定の識別子と dataset 版を付けて読み直すこと  |
| 推論     | 新しい学習器へ復元し、推論が有限値を返し、学習器の結果と一致すること           |

- 引数は `kadoka_training_smoke <fixture-dir> <work-dir>` です。終了コードは、成功0、失敗1、引数誤り2です。
- CI（`ci.yml` と `windows-build.yml`）は、インストール済みの `share/kadoka/training_smoke` と `bin/kadoka_training_smoke` で実行します。ビルド成果物に対する検査の原則に従います。
- `ci.yml` と `windows-build.yml` は、煙試験の標準出力と標準エラー出力を `build/training-smoke/smoke.log` にも書きます。`shell: bash`（pipefail 有効）を指定するため、`tee` を通しても煙試験の失敗は step の失敗になります。
- 両方の CI は、失敗時に `build/training-smoke`、`build/training-smoke-ctest`、`build/Testing/Temporary/LastTest.log` を artifact として保存します。
- 通常の CTest にも `training_smoke_test` として登録しています（`tests/training_smoke_test.cmake`）。ビルドしたバイナリに同梱データを与えて実行し、終了コード0、完了表示、checkpoint の出力を検査します。さらにもう一度実行し、固定 seed で checkpoint がバイト単位で一致することを検査します。制限時間は120秒です。`ctest --test-dir build -R training_smoke_test` で単独に実行できます。

### 失敗時の記録方法の選定

| 案                                   | 判断                                               |
| ----------------------------------- | ------------------------------------------------ |
| Actions の step ログだけに頼る              | 不採用。artifact として取得できず、出力前に失敗すると artifact が空になります |
| 煙試験の実行ファイルにログ出力を追加する                | 不採用。検査の対象を記録のために変える必要があります                       |
| workflow で `tee` を使い、CTest のログも保存する | 採用。実行ファイルを変えず、どの段階の失敗でも記録が残ります                   |

## 関連

- 関連Issue: [#43](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/43)（共通I/Fと reference trainer）、[#100](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/100)（CI の煙試験）
