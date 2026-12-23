# 学習器の共通契約（Trainer family）v1

- 目的: TD・Policy・Value・Q・Offline RL・League・Distillation・Multi-task・Ensemble の学習方式を、同じ設定・同じ学習sample・同じ checkpoint 照合で扱えるようにする共通契約を定めます。
- 状態: 一部実装（純粋部分のみ。学習本体・Raw / Integrated への接続は未実装）
- 最終確認日: 2026-12-23
- 関連: [学習器の共通インターフェースと reference trainer（v1）](REFERENCE_TRAINER_V1.md)、[Trainer v1](TRAINER_V1.md)、[Training Sample v1](TRAINING_SAMPLE_V1.md)、[Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md)、[学習テンプレートRegistry](../specifications/TRAINING_TEMPLATE_REGISTRY.md)、[Relabel Batch v1](../ai/RELABEL_BATCH_V1.md)、[Kadoka Best Manifest v1](../ai/KADOKA_BEST_MANIFEST_V1.md)
- 関連Issue: [#211](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/211)（学習ファミリを共通 Trainer として整理する。親 #205）

> **この文書は日本語正本（canonical document）です。**

## 要約

学習方式ごとに別々の学習器を作ると、設定・sample・checkpoint の扱いがずれます。この文書は、どの学習方式でも次の4点を同じ形で扱うための契約を定めます。

1. 学習方式の設定（方式・seed・dataset 版・ハイパーパラメータ）を検査し、既定値を埋めてから識別子（`config_hash`）を作ります。
2. 学習sampleは、観測した行動（`observed_action`）と、学習に使う教師値（`teacher_target`）を別の項目に分けます。生成元の強さ・信頼度・relabel 履歴・dataset の出所も持ちます。
3. 再開時は、識別子と dataset 版が一致する checkpoint だけを受け付けます。
4. n-step・λ-return・AWR 重みなど、学習方式に依らない純粋な計算を定めます。

学習本体（損失・勾配・モデル）と、Raw / Integrated への接続は、この版では含みません。

## 範囲

- 対象: 学習方式の一覧、学習設定の検査と識別子、学習sampleの検査、checkpoint の照合、n-step・λ-return・AWR 重み・sample 重みの計算、共通 Trainer の I/F（4操作）の定義。
- 対象外（依存先）:
  - 学習本体（損失・勾配・モデルの更新）。依存: 学習本体（[Reference Trainer](REFERENCE_TRAINER_V1.md) の `LinearSgdTrainer` は C++ 側の最小実装で、方式ごとの実装は後続）。
  - Raw Model / Integrated Model への接続。依存: モデル層の接続（[Kadoka Best Manifest v1](../ai/KADOKA_BEST_MANIFEST_V1.md) の層）と学習本体。
  - 対局評価による採用判定（League 評価）。依存: 対局評価（[League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)）と Core。
  - 大規模データ、GPU、分散学習。

## 実装の場所

| ファイル                                            | 役割                                                                       |
| ----------------------------------------------- | ------------------------------------------------------------------------ |
| `tools/trainer_family/trainer_contract.py`      | 学習方式の表、学習設定の検査と識別子、学習sampleの検査、checkpoint の照合、純粋計算、共通 Trainer の Protocol |
| `tests/trainer_family/trainer_contract_test.py` | 方式の表、sample の検査、設定の検査と識別子、再開の照合、手計算による純粋計算                               |

- 実行: `python3 -m unittest discover -s tests/trainer_family -p "*_test.py"`
- 純粋な標準ライブラリだけを使い、ファイルシステムや外部のプロセスには触れません。
- CTest には登録していません（既存の `tests/league_learning` と同じ扱い）。

## 学習方式

| 識別子                | 方式                             | 必要な教師値           | 必要な設定                                         |
| ------------------ | ------------------------------ | ---------------- | --------------------------------------------- |
| `td`               | TD                             | `value`          | `discount`                                    |
| `n_step`           | n-step                         | `value`          | `discount`、`n_steps`（1以上の整数）                  |
| `td_lambda`        | TD(λ)                          | `value`          | `discount`、`trace_decay`（0以上1以下）              |
| `policy`           | Policy                         | `policy`         | なし                                            |
| `value`            | Value                          | `value`          | なし                                            |
| `q`                | Q                              | `action_value`   | なし                                            |
| `policy_value`     | Policy+Value                   | `policy`、`value` | なし                                            |
| `offline_awr`      | Offline RL（advantage-weighted） | `advantage`      | `awr_beta`、`awr_max_weight`                   |
| `self_play_league` | Self-play / League             | `policy`、`value` | 生成元は `self_play` か `league`                   |
| `distillation`     | Distillation                   | `policy`、`value` | `teacher_id`（生成元は `teacher`）                  |
| `multi_task`       | Multi-task / Curriculum        | `value`          | `task_ids`（空でない文字列の重複なし配列）。sample に `task_id` |
| `ensemble`         | Ensemble                       | `value`          | `member_count`（2以上の整数）                        |

- 既定値は、`td`・`n_step` が `discount` = 0.99、`td_lambda` が `discount` = 0.99 と `trace_decay` = 0.8、`offline_awr` が `awr_beta` = 1.0 と `awr_max_weight` = 20.0 です（[後述](#%E6%95%B0%E5%80%A4%E3%81%AE%E6%A0%B9%E6%8B%A0)）。
- 割引率 `discount` は0より大きく1以下、`trace_decay` は0以上1以下、`awr_beta` と `awr_max_weight` は0より大きい有限値です。

## 学習設定と識別子

- 設定は `family`、`seed`（0以上の整数）、`dataset_version`（空でない文字列）、`hyperparameters` からなります。
- 識別子 `config_hash` は、既定値を埋めた後の設定を、鍵の順を固定した JSON にして SHA-256 を取り、`trainer_family/<方式>/sha256=<16進数>` の形で作ります。
- 既定値を明示した設定と省略した設定は同じ識別子になります。`hyperparameters` の挿入順は識別子に影響しません。
- 再開は `check_resume` で照合します。識別子と `dataset_version` の両方が一致しなければ `ResumeMismatchError` にします。

## 学習sampleの契約

| 項目                | 型と規則                                                                       |
| ----------------- | -------------------------------------------------------------------------- |
| `sample_id`       | 空でない文字列                                                                    |
| `observed_action` | `move_usi` だけを持つ辞書。観測した行動（データ上で実際に指した手）                                    |
| `teacher_target`  | 教師値の辞書。鍵は `policy`・`value`・`action_value`・`advantage` のいずれかだけ              |
| `source`          | `type`（`self_play`・`league`・`human`・`teacher`）、`id`、`strength`（0以上1以下の有限値） |
| `confidence`      | 0以上1以下の有限値                                                                 |
| `relabel_history` | `method` と `version`（1以上の整数）の配列。順序に意味があり、並べ替えない                            |
| `provenance`      | `dataset_version` と `source_id`（いずれも空でない文字列）                               |
| `task_id`（任意）     | 空でない文字列。`multi_task` では必須                                                  |

- `observed_action` と `teacher_target` は別の項目です。観測行動を教師値の辞書へ混ぜると拒否します。観測行動と教師値が違うことは、学習の前提として許します。
- 教師値の規則: `policy` は手から確率への辞書で、確率は0以上の有限値、合計は1（誤差1e-9以内）です。`value` と `action_value` は -1 以上 1 以下の有限値です（手番側から見た結果と同じ尺度。[Trainer v1](TRAINER_V1.md) の `result` と同じ）。`advantage` は有限の数です。
- 方式ごとの検査は `validate_sample(sample, family)` で行います。必要な教師値の種類が無い、生成元の制限に合わない、`multi_task` で `task_id` が無い場合を拒否します。
- relabel は生成元ではなく `relabel_history` に記録します。relabel によって sample の重みは変えません。
- sample の重み `sample_weight` は、`source.strength` と `confidence` の積です（0以上1以下）。

## 共通 Trainer の I/F

`TrainerContract`（Protocol）は、[学習器の共通インターフェース](REFERENCE_TRAINER_V1.md)の C++ の `Trainer` と同じ4操作を定めます。

| 操作                     | 内容                                  |
| ---------------------- | ----------------------------------- |
| `train_epoch(samples)` | 1epoch 学習し、平均損失を返す                  |
| `predict(features)`    | 予測値を返す                              |
| `save_state(metrics)`  | 再開に必要な状態を checkpoint 用の値にする         |
| `restore_state(state)` | checkpoint の値から状態を戻す。識別子が合わなければ拒否する |

この Protocol は型の定義だけで、実装を含みません。実装は学習本体に依存するため後続で行います。

## 純粋計算

| 関数                                     | 式                                                      | 備考                                                          |
| -------------------------------------- | ------------------------------------------------------ | ----------------------------------------------------------- |
| `n_step_return(rewards, V, γ)`         | G = r_0 + γ r_1 + … + γ^(n-1) r\_(n-1) + γ^n V         | 末尾の bootstrap 値 V から逆順に計算する                                 |
| `lambda_return(rewards, values, γ, λ)` | G_t = r_t + γ((1-λ) V\_(t+1) + λ G\_(t+1))、G_n = V（末尾） | `values[t]` = V(s\_(t+1))。λ=0 は1段 TD、λ=1 は各時刻の n-step と一致する |
| `advantage_weight(A, β, max)`          | min(exp(A/β), max)                                     | A/β が log(max) 以上なら max を返し、オーバーフローを避ける。極端に小さい A では0になる     |
| `sample_weight(sample)`                | strength × confidence                                  | 入力の sample を先に検査する                                          |

## 数値の根拠

| 値                       | 値の根拠                                                                                                                          |
| ----------------------- | ----------------------------------------------------------------------------------------------------------------------------- |
| `discount` = 0.99       | 既存の `td_value_baseline`（[学習テンプレートRegistry](../specifications/TRAINING_TEMPLATE_REGISTRY.md)、`tools/training_recipe`）の既定値に合わせる |
| `trace_decay` = 0.8     | 既存の `td_value_baseline` の既定値に合わせる                                                                                             |
| `awr_beta` = 1.0        | 既存の類似実装がないため未確定（#211）。学習本体の実装時に学習結果で調整する                                                                                      |
| `awr_max_weight` = 20.0 | 既存の類似実装がないため未確定（#211）。学習本体の実装時に調整する                                                                                           |

## テスト観点

`tests/trainer_family/trainer_contract_test.py` は次を確認します。

- 方式は12件で、Issue #211 の対象一覧に対応すること。既定値が既存テンプレートと一致すること。
- 正しい sample が通ること。観測行動の混入、確率の合計違い、負の確率、値の範囲外、未知の生成元、NaN、relabel の版0、provenance の空、未知の項目を拒否すること。
- 方式ごとの必要な教師値、生成元の制限、`multi_task` の `task_id` を検査すること。
- sample の重みが強さと信頼度の積であり、relabel で変わらないこと。
- 既定値の有無で識別子が変わらず、種が変わると識別子も変わること。不正な設定を拒否すること。
- 再開時に識別子と dataset 版を照合すること。
- n-step の手計算（1, 0, 2、末尾 4、γ=0.5 で 2.0）。λ=0 が1段 TD、λ=1 が n-step と一致すること。λ=0.5 の手計算（[1.5, 1.0]）。
- AWR 重みの手計算、上限での頭打ち、大きな A でオーバーフローしないこと。

## 未解決事項

- AWR の温度 `awr_beta` と重みの上限 `awr_max_weight` の値は未確定です（#211）。既存の類似実装がないため、学習本体で決めます。
- 学習本体（方式ごとの損失・勾配・モデル）は未実装です（依存: 学習本体）。
- Raw Model / Integrated Model への接続は未実装です（依存: モデル層の接続と学習本体）。
- 対局評価による採用判定への接続は未実装です（依存: 対局評価と Core）。
- checkpoint の保存・読込（`save_state` と `restore_state` の符号化）は、C++ 側の [Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md) と合わせて後続で定めます。
