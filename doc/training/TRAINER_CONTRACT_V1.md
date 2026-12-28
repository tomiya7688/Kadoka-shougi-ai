# 学習ファミリの共通 Trainer 契約（v1）

- 目的: TD・Policy・Value・Offline RL・Distillation など学習の系統を、同じ契約（観測された手と教師の分離、出所、共通設定、checkpoint、検証）で扱えるように定めます。
- 状態: 一部実装（契約、軽量 reference 実装、Raw / Integrated 向け manifest の作成、#205 の共通 Trainer I/F への接続、系統別の更新式、表形式の系統別学習器（重み付き学習、保存と再開、学習率などの自動調整、CLI と GUI からの起動）はテスト付き。仕様不足の項目は決定済み。実データでの長時間学習は未実行。残りは依存先の Issue（下の「未実装（依存先）」）のみ）
- 最終確認日: 2026-12-28
- 親ページ: [学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)
- 関連: [Trainer v1](TRAINER_V1.md)、[Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md)、[教師データの出所と過学習の防止 v1](TRAINING_DATA_SOURCES_V1.md)、[Training Sample v1](TRAINING_SAMPLE_V1.md)、[Kadoka Best Manifest v1](../ai/KADOKA_BEST_MANIFEST_V1.md)
- 関連Issue: [#211](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/211)（本設計の親）、[#205](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/205)（共通 Trainer I/F の親。本設計はその `TrainerLike` に載せる）、[#43](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/43)（共通I/Fと reference trainer）

> **この文書は日本語正本（canonical document）です。**

## 要約

学習の系統（TD、Policy、Value、Q、Policy+Value、Offline RL、Self-play、Distillation、Multi-task、Ensemble）は、同じ学習の流れ（データ → 更新 → 保存 → 復元 → 検証）を持ちます。この文書は、その共通の契約を定めます。

中心は次の4点です。

1. 指された手（observed action）と教師値（teacher target）を別々に持ちます。指された手を、そのまま正解として学ばせません。
2. 教師ごとに、出所の強さ、確からしさ、付け替え履歴、データの出所（版と識別子）を残します。
3. 共通設定（系統、特徴量の数、学習率、種、設定の識別子、dataset 版）から、学習器と checkpoint の照合値を同じ値で作ります。
4. 検証は、学習に使わなかった学習1件群の平均二乗誤差で評価します。

系統ごとの損失や更新式は、この契約の上に後続の学習器として作ります。

## 範囲

- 対象（本 v1）: 学習1件の契約、共通設定の検査と写像、checkpoint 照合値の作成、検証の平均二乗誤差、Raw / Integrated 向け Kadoka Best Manifest の作成。
- 系統ごとの学習器と重み付き学習は「決定した仕様（#211）」の節で扱います。
- model・checkpoint の id と version の命名は「仕様不足の決定（#211）」の節で定めています。
- 対象外（未実装）: 学習と検証の分割、dataset の登録（依存先 #547）。

## Issue #211 の対象と現在の状態

| 対象（Issue 本文）                             | 本 v1 での扱い                                                                       | 状態                                  |
| ---------------------------------------- | ------------------------------------------------------------------------------- | ----------------------------------- |
| TD / n-step / TD(lambda)                 | `LearningFamily::td`、`n_step_td`、`td_lambda`。更新式は `learning_updates.hpp`        | 学習器を実装（合成データで試験）                    |
| Policy / Value / Q                       | `LearningFamily::policy`、`value`、`q`                                            | 学習器を実装（合成データで試験）                    |
| Policy+Value                             | `LearningFamily::policy_value`。方策と Value の更新式を組み合わせる（新しい式は無し）                   | 学習器を実装                              |
| Offline RL / advantage-weighted learning | `LearningFamily::offline_rl`。`advantage_weight` と `weighted_td0_update`         | 学習器を実装（データはファイルで指定）                 |
| Self-play / league learning              | `LearningFamily::self_play`。`self_play_outcome_targets`                         | 学習器を実装。リーグとの接続は未実装                  |
| Distillation                             | `LearningFamily::distillation`。`distillation_gradient`                          | 学習器を実装（教師の論理値はデータで渡す）。教師モデルの読込は未実装（依存先 #292、#279。いずれも open）  |
| Multi-task / curriculum                  | `LearningFamily::multi_task`。`multi_task_loss`                                  | 学習器を実装。カリキュラムの進行は未実装                |
| Ensemble                                 | `LearningFamily::ensemble`。`integrated_update`                                  | 学習器を実装（構成要素の管理と保存を含む）               |
| 軽量 reference implementation              | `LinearSgdTrainer`（[学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)） | 実装済み（テスト: `reference_trainer_test`） |

## 共通要件の対応

| 要件                                        | 実装                                                                                                   | テスト                                                                               |
| ----------------------------------------- | ---------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------- |
| observed action と teacher target の分離      | `TrainingRecord::observed_action` と `teacher_target`。学習には `teacher_target` だけを使う                     | `trainer_contract_test`（分離、空の observed action の拒否）                                |
| source strength / confidence / relabel 履歴 | `source_strength`、`confidence`（0 以上 1 以下）、`relabel_history`（空要素の拒否）                                  | `trainer_contract_test`（範囲外と空要素の拒否）                                               |
| checkpoint / resume                       | `to_checkpoint_compatibility`、`to_reference_config`。復元は `LinearSgdTrainer::restore_state`            | `trainer_contract_test`（契約経由の復元が一致、別の設定の拒否）                                       |
| Raw / Integrated への接続                     | `make_trainer_manifest`。共通設定を `to_manifest_config` で manifest の config へ写し、`validate_manifest` で検査する | `trainer_manifest_test`（Raw・Integrated の作成、hash の一致と種による変化、学習率の再読込、full と不正参照の拒否） |
| validation                                | `validation_mse`（学習に使わない記録で評価する）                                                                     | `trainer_contract_test`（手計算との一致、空の拒否）                                             |
| seed                                      | `TrainerContractSpec::seed` を学習器の設定へそのまま写す                                                           | `reference_trainer_test`（同じ種で決定的）                                                 |
| dataset provenance                        | `DatasetProvenance`（`dataset_version`、`source_id`）。空を拒否                                              | `trainer_contract_test`                                                           |

## 契約の型

| 型・関数                                                                         | 役割                                                                | 宣言の場所                                                                                                                          |
| ---------------------------------------------------------------------------- | ----------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------ |
| `LearningFamily`、`learning_family_name`                                      | 学習の系統と識別名                                                         | `tools/reference_trainer/include/kadoka/training/trainer_contract.hpp`                                                         |
| `TrainingRecord`、`DatasetProvenance`                                         | 学習1件と出所                                                           | 同上                                                                                                                             |
| `TrainerContractSpec`                                                        | 共通設定                                                              | 同上                                                                                                                             |
| `validate_training_record`、`to_training_example`                             | 学習1件の検査と、学習器へ渡す形への変換                                              | 同上（実装: `tools/reference_trainer/src/trainer_contract.cpp`）                                                                     |
| `validate_contract_spec`、`to_reference_config`、`to_checkpoint_compatibility` | 共通設定の検査と写像                                                        | 同上                                                                                                                             |
| `validation_mse`                                                             | 検証の平均二乗誤差                                                         | 同上                                                                                                                             |
| `to_manifest_config`、`make_trainer_manifest`                                 | 共通設定から manifest の config を作り、Raw / Integrated の manifest を検証付きで作る | `tools/reference_trainer/include/kadoka/training/trainer_manifest.hpp`（実装: `tools/reference_trainer/src/trainer_manifest.cpp`） |

- CMake: `kadoka_shogi_reference_trainer` に `trainer_contract.cpp` と `trainer_manifest.cpp` を含め、`kadoka_shogi_best_manifest` へリンクします。テストは `trainer_contract_test`、`trainer_manifest_test`（CTest 名も同じ）です。

## 不正入力の扱い

| 入力                                                  | 扱い                                                     |
| --------------------------------------------------- | ------------------------------------------------------ |
| 特徴量の数が違う、値が有限でない                                    | `invalid_argument`                                     |
| `observed_action` が空                                | `invalid_argument`                                     |
| `teacher_target` が有限でない                             | `invalid_argument`                                     |
| `source_strength` / `confidence` が 0 以上 1 以下でない     | `invalid_argument`                                     |
| `relabel_history` に空の要素がある                          | `invalid_argument`                                     |
| `dataset_version` / `source_id` が空、`config_hash` が空 | `invalid_argument`                                     |
| `feature_count` が 0、`learning_rate` が正の有限値でない       | `invalid_argument`                                     |
| 検証の記録が空                                             | `invalid_argument`                                     |
| checkpoint の識別子が一致しない                               | `runtime_error`（`LinearSgdTrainer::restore_state` の仕様） |

## #205 の共通 Trainer I/F への接続（#211 の継続）

Issue #205 の `TrainerLike`（`tools/ai_technique/include/kadoka/ai_technique/contract.hpp`）に学習ファミリを載せます。宣言は `tools/ai_technique/include/kadoka/ai_technique/learning_family.hpp` にあります。

| 型・関数                                                                                    | 役割                                                                              |
| --------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------- |
| `LearningFamily`、`learning_family_name`、`learning_family_from_name`、`kLearningFamilies` | 学習の系統（12 種）と名前の相互変換。Issue の一覧の curriculum は multi_task に含める                     |
| `TeacherAnnotation`                                                                     | 教師値の出所の強さ、確からしさ、付け替え履歴、出所の識別子                                                   |
| `validate_teacher_annotation`、`teacher_weight`                                          | 付加情報の検査と、重みの積（source_strength × confidence。重み付き学習の器が使う）                         |
| `LearningRecord<Move>`                                                                  | #205 の `Experience` と付加情報の組。観測された手は `experience.move`、教師値は `experience.outcome` |
| `LearningFamilyConfig`、`validate_learning_family_config`                                | 系統、#205 の `TrainingConfig`、dataset の版。空の版と比率の違反を拒否                              |
| `validate_learning_records`                                                             | 教師値の無い記録と付加情報の違反を拒否                                                             |
| `checked_learning_train`、`checked_learning_evaluate`                                    | 検査後に #205 の `checked_train`、`checked_evaluate` へ渡す                              |
| `MeanOutcomeTrainer`                                                                    | `TrainerLike` を満たす軽量 reference。教師値の平均を学び、平均二乗誤差（`mse`）で検証する                     |

- 観測された手と教師の分離: 学習と検証は `outcome`（教師値）だけを使います。`move` を変えても学習結果と checkpoint は変わりません（`kadoka_ai_technique_learning_family_test`）。
- 付加情報（source_strength、confidence、relabel_history）は記録に残します。`MeanOutcomeTrainer` は重みを使わず、重み付き学習の器の Issue で使います（依存先）。
- checkpoint は `kadoka-mean-outcome-v1` の見出し、平均、件数の 1 行 2 項目です。見出しが違えば `runtime_error`、未学習で書けば `logic_error` です。
- 試験: `kadoka_ai_technique_learning_family_test`（系統名の往復、付加情報の既定と拒否、手計算の平均 0.4 と検証 mse 0.18、checkpoint の往復、拒否の各経路）。

### #211 の決定（継続の経緯、既定値、退けた案）

- 枝の選択: `origin/claude/ai-issue-211-*` のうち、main より先行し最も新しいのは `claude/ai-issue-211-cont-1798030000`（2026-12-24 最終更新。3 コミット先行）でした。他の `w126`・`w210n`・`w70` は 2026-12-23 の作業で、先行 1 から 2 コミットでした。最新の枝を選び、その上で main を取り込みました（既に最新）。
- 依存の取り込み: #205 の共通 Trainer I/F は `origin/claude/ai-issue-205-cont-1798200000` にあり、main の上の 2 コミットでした。依存先を先に使うため、この枝へ取り込みました（衝突なし）。
- 既定値（#211 で決定）: `source_strength` と `confidence` の既定は 0.5。1.0 は出所の未検証な教師を全面的に信じるため退けました。0.0 は重みが 0 になり学習に一切使われないため退けました。`source_id` は既定で空にし、付け忘れを検査で拒否します。
- 系統の数: Issue の一覧を 12 系統に畳みました（curriculum を multi_task に含める）。系統ごとの識別子を増やす場合は `learning_family_name` と `kLearningFamilies` を同時に変えます。
- 学習率や学習の規模の値は、自動調整（検証損失による選択）で学習データごとに決めます。合成データでの結果は「合成データでの試験（#211）」に書きます。実データの学習は未実行です。

## 決定した仕様（#211）

系統別の学習器の本体を `tools/family_learner` に置きます。更新の式は `learning_updates.hpp` と `layer_update_contract.hpp` だけを使います。

### 選んだ案と退けた案

| 項目               | 選んだ案と理由                                                                                                                                                                                                                                                        | 退けた案                                                                   |
| ---------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------- |
| 重みの形             | 局面のキー（SFEN などの文字列）と手を見出しにした表。既存の式は評価値と論理値に対する式なので、そのまま適用できます                                                                                                                                                                                                   | 特徴量の線形モデル・ニューラルネット。勾配を特徴量へ伝える新しい式とゲーム側の特徴抽出（#208）が要ります。表は未知の局面へ汎化しません  |
| 登録               | 学習テンプレート registry（#66）へ `learner_<系統名>` を12件登録します。一覧・範囲・既定値の正本です。`trainer_type` は近い既存の3種へ割り当てます                                                                                                                                                                | `TrainerType` を12種へ増やす案。永続化の schema の互換が変わります                          |
| Raw / Integrated | Raw は単一の学習器、Integrated は構成要素の組です。[AI技術カタログ](../ai/AI_TECHNIQUE_CATALOG_V1.md) の「raw は学習済みモデル単体、integrated は統合」と、[Kadoka Best Manifest](../ai/KADOKA_BEST_MANIFEST_V1.md) の「Integrated は model または component 参照」に基づきます。`ensemble` だけが Integrated、他の11系統は Raw です | 全系統に層の選択を付ける案。採用の乱数が無い構成要素は同じ値になり、意味がありません。方策の Integrated は結合の規則がありません |
| 構成要素ごとの重み        | 全要素で同じです。統合の予測は `ensemble_predict`（算術平均）で、要素を区別する根拠が既存の設計書にありません。行の重みは全要素へ共通に掛けます                                                                                                                                                                              | 要素ごとの重みを持つ案。値を決める根拠も更新の式もありません                                         |
| 重み付き学習           | 行の重み `source_strength × confidence` を、TD 系は `weighted_td0_update` の重み、方策系は有利さへの掛け算、蒸留は勾配の掛け算にします。重み0の行は重みを変えません                                                                                                                                                | 出所ごとの固定の係数表。根拠の数値がありません                                                |
| 学習データ            | タブ区切りの9列のファイル。同じ系列の連続する行を対局の順とし、次の行を次の局面、最後の行の次の評価を0とします。指定が無ければ固定の合成データです                                                                                                                                                                                     | 次の局面の列を持つ案。n-step と TD(lambda) の系列が表せません                               |
| GUI              | 既存の配信サーバー（`tools/ui_server/serve.py`）に学習の起動を足します。`--learner-cli` を指定した時だけ有効で、学習1件につき CLI を1回起動します                                                                                                                                                              | 別のサーバー。画面の入口が分かれます。常駐プロセス（ADR-0003 の合法手の生成向け）は、1回で終わる学習には要りません         |

### 学習器の一覧と教師値

| 系統             | 表示名                  | 1行の更新                                                   |
| -------------- | -------------------- | ------------------------------------------------------- |
| `value`        | 価値の教師あり学習            | V(s) を `target` へ                                       |
| `td`           | TD(0) 価値学習           | V(s) を `td0_target(reward, V(次))` へ                     |
| `n_step_td`    | n-step TD 価値学習       | `n_step_return` へ                                       |
| `td_lambda`    | TD(lambda) 価値学習      | 系列の更新前の値から `td_lambda_targets` を作る                      |
| `self_play`    | 自己対局の結果学習            | 系列の先頭行の `target` を先手の結果として `self_play_outcome_targets`  |
| `q`            | Q 学習                 | Q(s,a) を `q_learning_target(reward, Q(次))` へ            |
| `policy`       | 方策勾配学習               | 有利さ `target` で `reinforce_logit_update`                 |
| `policy_value` | 方策と価値の学習             | 有利さ `target - V(s)` の方策更新と V(s) の更新                     |
| `offline_rl`   | オフラインRL（advantage重み） | `advantage_weight(target - V(s))` を有利さにした方策更新と V(s) の更新 |
| `distillation` | 蒸留                   | `distillation_gradient` を学習率で1歩下る（教師の論理値は列で渡す）          |
| `multi_task`   | 多課題学習（価値と方策）         | 課題の重みを各更新へ掛け、`multi_task_loss` を診断値にする                  |
| `ensemble`     | アンサンブル（Integrated層）  | 構成要素を種から決まる採用で `integrated_update`                      |

指し手（`action`）は方策の添字と Q の見出しにだけ使い、正解の強さは教師値から決めます。

### 既定値

| 項目                                                                | 既定値                         | 根拠                              |
| ----------------------------------------------------------------- | --------------------------- | ------------------------------- |
| `learning_rate` | 未指定なら学習データから自動で選ぶ。探索の初期値 0.001、範囲 0.00001 から 1 | 初期値と下限は #66 の参照テンプレート、上限は更新式の条件 (0, 1]。値は検証損失で選ぶ（#211） |
| `max_weight` | 探索。初期値 20、範囲 1e-6 から 1e6 | 初期値は探索の出発点。値は検証損失で選ぶ（#211） |
| `beta`、`temperature` | 探索。初期値 1、範囲 1e-6 から 1e6 | 初期値は探索の出発点。値は検証損失で選ぶ（#211） |
| `n_step` | 探索。初期値 1、範囲 1 から 1024 | 初期値は TD(0) と同じ。値は検証損失で選ぶ（#211） |
| `member_count`、`inclusion_probability` | 探索。初期値 2（組になる最小の数）、0.5。範囲 2 から 64、0 から 1 | 初期値は探索の出発点。値は検証損失で選ぶ（#211） |
| `value_task_weight`、`policy_task_weight` | 1 | 分布・尺度・課題の比を変えない値 |

### 保存・再開・起動

- モデルは `kadoka-family-learner-v1` の見出しを持つテキストで、系統、設定、種、周回数、乱数の消費数、重みを持ちます。末尾の `end` が無い、途中で切れたファイルは読みません。
- 再開は、系統・周回数以外の設定・種が一致する場合だけです。2周と3周の再開は、5周の連続学習と同じ結果になります。
- 起動: `cmake --build build --target kadoka_family_learner` のあと、`python3 tools/ui_server/serve.py --learner-cli build/kadoka_family_learner` を実行し、`/learner/index.html` を開きます。CLI は `--list`、`--learner 系統 --model 出力先 [--data ファイル --dataset-version 版] [--param 名前=値] [--seed 整数] [--resume]` です。
- 自動調整（#211）: `--param` で指定されていない調整対象（学習率、n_step、beta、max_weight、temperature、member_count、inclusion_probability のうち系統が持つもの）は、`tune_parameters` が学習データから選びます。系列単位の K 折（K は系列数と 4 の小さい方。系列が 1 つだけなら学習データで代用）で、各折の学習用で学習した後の検証損失（value_mse、policy_nll、q_mse の和）の平均が最小の値を選びます。学習率を先に選び、他は順に 1 周だけ調整します。結果は応答の `tuned` と `validation_episodes` に出し、モデルの parameters へ保存します。
- dataset の版: 合成データ（`--data` を省略）は `--dataset-version` を省略すると、学習データの内容から `records-` と 16 桁の FNV-1a ハッシュを作ります（同じ内容なら同じ版）。実データ（`--data`）は版の指定が必要です。
- GUI の接続点: `GET /api/learners`（一覧）と `POST /api/learners/train`（起動）。待ち受けは 127.0.0.1 だけで、ローカル以外の `Host`、JSON 以外の本文、8 MiB（#211 で決定。学習の指定は名前と数値だけで、数 KB に収まるため）を超える本文、同時の2件目を拒否します。モデル名はパスの区切りを含められません。
- 試験: `family_learner_test`（手計算、重み、全系統の学習、保存と再読込、再開の一致、拒否）、`ui_learner_test`（一覧、全系統の起動、データ指定、再開、拒否）。

## 合成データでの試験（#211）

- 対象: `synthetic_learner_records`（`kadoka_family_learner` に `--data` を付けない時の学習データ）。結果 1 の系列 2 本（手 a）と -1 の系列 2 本（手 b）、各 3 手。
- 修正の経緯: 旧版は両方の結果で同じ局面を共有したため、教師値の平均が 0 になり、学習しない学習率 1e-5（下限）が多くの系統で選ばれていました。局面の鍵を結果ごとに分け（`g0`..`g2`、`b0`..`b2`）、蒸留の教師の論理値を結果と同じ向きにしました。
- 修正の経緯 2: 自己対局の検証は、結果をそのまま比べていたため、学習時の手番ごとの符号と合わず損失が 0.9 のままでした。診断の教師値を学習時と同じ手番ごとの符号に揃えました（`diagnosis_targets`）。
- 試験の方法: `build/kadoka_family_learner --learner <系統> --model <出力> --seed 1`（系列単位の K 折、K = 4）。選んだ値と検証の指標は次の通りです。

| 系統 | 選んだ値 | 検証の指標（診断） |
| --- | --- | --- |
| `value` | learning_rate 1 | value_mse 4.5e-13 |
| `td` | learning_rate 1 | value_mse 1.7e-4 |
| `n_step_td` | learning_rate 1、n_step 4 | value_mse 1.7e-4 |
| `td_lambda` | learning_rate 1 | value_mse 1.7e-4 |
| `self_play` | learning_rate 1 | value_mse 4.5e-13 |
| `q` | learning_rate 1 | q_mse 0.333 |
| `policy` | learning_rate 0.0316 | policy_nll 0.667 |
| `policy_value` | learning_rate 0.316 | policy_nll 0.913、value_mse 5.1e-4 |
| `offline_rl` | learning_rate 1、beta 0.316、max_weight 100 | value_mse 4.5e-13、policy_nll 0.030 |
| `distillation` | learning_rate 1、temperature 1e-6 | policy_nll 0 |
| `multi_task` | learning_rate 0.1 | total_loss 0.945 |
| `ensemble` | learning_rate 1、member_count 32、inclusion_probability 0.9 | value_mse 2e-11 |

- 読み方: 1（上限）や 1e-6（下限）が選ばれた項目は、合成データの教師値が局面ごとに一定なため、大きい学習率ほど早く収束することを示します。実データで同じ値になるとは限らないため、学習のたびに自動調整します。
- 限界: 方策系の `policy_nll` は、観測された手と有利さの符号の関係で決まります。合成データでは、負の有利さの手を観測した系列があるため、学習率の判断の目安になりません。蒸留の温度は、合成データでは差が出ないため境界の値が選ばれました。
- 検証: `family_learner_test`（手計算、重み、全系統の学習、保存と再読込、再開の一致、自動調整、拒否）と `ui_learner_test` が通ります。

## 系統別の更新式（#211）

依存しない純粋な更新式を `tools/ai_technique/include/kadoka/ai_technique/learning_updates.hpp` に置きます。学習の本体は「決定した仕様（#211）」の表形式の学習器です。割引率・学習率・温度・beta などは呼び出し側が指定し、この層は既定値を持ちません。

| 関数                                          | 式                                                                                     | 検査                                   |
| ------------------------------------------- | ------------------------------------------------------------------------------------- | ------------------------------------ |
| `td0_target`、`td0_update`                   | target = reward + discount × next_value、value' = value + step_size × (target − value) | 割引率は [0, 1]、学習率は (0, 1\]             |
| `weighted_td0_update`                       | 学習率 × 重み（[0, 1]。source_strength × confidence を想定）で `td0_update` と同じ式。重み 0 は変更なし       | 重みは [0, 1]                           |
| `n_step_return`                             | G = Σ discount^k × reward_k + discount^n × bootstrap_value                            | 報酬の列は空でない                            |
| `td_lambda_targets`                         | G[t] = r[t] + γ((1 − λ) V[t+1] + λ G[t+1])、G[n] = V[n] から後ろ向き                         | values は rewards より 1 つ多い、λ は [0, 1] |
| `q_learning_target`                         | target = reward + γ max(Q(next))                                                      | 行動価値の列は空でない                          |
| `softmax`、`reinforce_logit_update`          | logits'[i] = logits[i] + lr × advantage × (1[i = a] − p[i])                           | 添字は範囲内、学習率は正                         |
| `advantage_weight`                          | w = min(exp(advantage / β), max_weight)                                               | β と上限は正                              |
| `self_play_outcome_targets`                 | 手ごとに符号が交互に変わる結果（先手視点の結果 × ±1）                                                         | 結果は [-1, 1]                          |
| `distillation_gradient`                     | g[i] = (softmax(s / T)[i] − softmax(t / T)[i]) / T                                    | 温度は正、長さは同じ                           |
| `multi_task_loss`                           | Σ weights[k] × losses[k]                                                              | 重みは 0 以上                             |
| `ensemble_predict`、`ensemble_member_update` | 平均、採用（included）されたメンバーだけ TD(0) 式で更新                                                   | 予測は空でない                              |
| `td_lambda_trace_step` | 表形式の累積の適格度トレースで1手ぶんの逐次更新。δ = r + γV(次) − V(今)、トレースに 1 を加えてから全状態を δ × トレースで更新し、トレースを γλ で減衰 | λ と γ は [0, 1]、学習率は (0, 1\]、長さと添字、トレースは 0 以上 |

- 試験: `kadoka_ai_technique_learning_updates_test`。手計算との一致、合成データ（一定の教師値への収束、2 腕バンディットで報酬の腕の確率が 0.9 超）、拒否の各経路。
- 試験で使う学習率 0.1・0.5、有利さ 2.0、重み 0.5 などは手計算用の値です（#211 仮）。実験の規模の値は実験計画で定めます。
- 重み付き学習: `source_strength × confidence` を各更新へ掛けます。系統ごとの掛け方は「決定した仕様（#211）」に書きます。
- TD(lambda) の逐次更新（`td_lambda_trace_step`）は合成データと手計算で試験します（手計算は学習率 0.5、割引 1、λ 0.5 の 2 手）。
- 未実装（依存先）: Self-play のリーグ登録（#428）、Distillation の教師モデルの読込（依存先 #292、#279。いずれも open のため止めます）、Multi-task のカリキュラムの進行（#263）。

## 未実装（依存先）

依存先の Issue がある項目は、ここで止めます（依存先を本書では作りません）。

- 自己対局のリーグ登録（依存先: [#428](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/428)「Kadokaリーグ対戦から各AIを学習させる」）。
- 蒸留の教師モデルの読込（依存先: [#292](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/292)「Cross-game Teacher Distillation」と [#279](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/279)「Privileged Teacher / Deployable Student」。2件とも open で未完のため、ここで止めます。どちらを前提にするかは Issue 側で決めます。本書では依存先を作りません）。
- 多課題のカリキュラムの進行（依存先: [#263](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/263)「Adaptive Dataset Curriculum」）。
- 学習と検証の分割、dataset の登録（依存先: [#547](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/547)「Dataset Registry」）。学習器の CLI は系列単位の 1/4 を自動調整に使い、全体の分割は呼び出し側の責務です。
- Game Adapter（#208）への接続。
- 重み付き学習: 系統別の学習器は重みを使います。`LinearSgdTrainer` と `MeanOutcomeTrainer` は重みを使いません（既存の Trainer は変えていません）。

## 仕様不足の決定（#211）

Issue #211 の本文に無かった値・規則は、次の案を比べ、根拠の多い案を選びました。推測で確定した値は、この表に理由を書きます。

| 項目 | 選んだ案と根拠 | 退けた案と理由 |
| --- | --- | --- |
| model・checkpoint の id と version | `kadoka.model.<系統>`、`kadoka.checkpoint.<系統>`、version は package_version と同じ（[Kadoka Best Manifest v1](../ai/KADOKA_BEST_MANIFEST_V1.md) の「学習器由来の参照の既定値」）。系統を id に含めると、同じ構成で系統の違う model を区別できます | 連番（採番の状態を保存する場所が無い）、設定 hash（長く読めない）、dataset 版（1 model が複数 dataset を含むため対応が一意にならない） |
| manifest の package_version | 呼び出し側が指定し、空でないことだけ検査します。ソースに版の定義が無いため固定値を置きません | 固定値 `1.0.0`（出所が無い）、dataset 版（一意にならない） |
| manifest の config の 6 key | `trainer_family`、`feature_count`、`learning_rate`、`seed`、`trainer_config_hash`、`dataset_version` を v1 の正本とします。変更は本書と `tests/trainer_manifest_test.cpp` を同時に更新し、契約の版を上げます | 自由な key（検査できない） |
| source_strength と confidence の既定値 0.5 | 中立の値です。出所が不明な教師の重みを半分にします | 1.0（未検証の教師を全面的に信じる）、0.0（重みが 0 になり学習に使われない） |
| 重み付き学習の式 | 行の重み `source_strength × confidence` を各更新式の重みへ掛けます。重み 0 の行は値を変えません | 出所ごとの係数表（根拠の数値が無い） |
| 学習率と学習の規模 | 学習データの検証損失で座標降下により選びます。学習率を先に、残りを順に 1 周します。結果は「合成データでの試験（#211）」に書きます | 固定の既定値（系統ごとの根拠が無い）、全組み合わせの格子探索（件数が指数的に増える） |
| 自動調整の検証の分け方 | 系列単位の K 折（K は系列数と 4 の小さい方）。同じ系列の行を学習と検証に分けません | 行単位の分割（同じ対局の局面が両方に入り漏洩する）、固定の 1 分割（系列が少ないと結果が不安定） |
| 探索の目盛り | 大きさの値は 10 の累乗（範囲の端を含め、前後に √10 倍も試す）、整数は下限から 2 倍ずつ、確率は 0.1 刻み | 等間隔（桁をまたぐ探索ができない） |
| dataset の版 | 合成データは学習データの内容の FNV-1a hash（`records-` と 16 桁）。実データは版の指定を必須にします | 固定文字列（内容が変わっても同じ版になる）、実行日時（再現できない） |

### Raw / Integrated の更新契約（#211 の実装範囲と残り）

- 実装範囲（依存しない部分）: `tools/ai_technique/include/kadoka/ai_technique/layer_update_contract.hpp` に、2 層の入出力の型と `raw_update`、`integrated_update` を置きます。式は `learning_updates.hpp` の `weighted_td0_update`、`ensemble_predict`、`ensemble_member_update` だけを使い、新しい式は作りません。
  - Raw: 単一の評価値を、`teacher_target` と重み（`source_strength` × `confidence` を想定）で教師値へ近づけます。重み 1 なら `td0_update` と一致します。
  - Integrated: 構成要素（component）の組の評価値を、採用された要素だけ更新します。予測は更新前の平均です。採用されない要素は値を変えません。
- 定義（#211 で決定。Issue 本文に指定がないため、層の名前と役割を manifest の層名に合わせた）: Raw は単一の学習器、Integrated は構成要素の組とします。層名は manifest の `raw`、`integrated` と同じ綴りです。
- 試験: `kadoka_ai_technique_layer_update_contract_test`（手計算、Raw と `td0_update` の一致、採用されない要素の不変、合成データの収束、層名、拒否の各経路）。
- 残り（依存先または未決定）:
  - 構成要素ごとの重みは「決定した仕様（#211）」で「全要素で同じ」と決めました。
  - 方策（論理値）は Raw だけです。方策の Integrated は対象外です。
  - 構成要素の管理と保存は ensemble 学習器で実装しました。manifest への層ごとの接続の既定値は既存の manifest 節のままです。
  - Game Adapter（#208）への接続は含みません。

## 実装の配置

| ファイル                                                                                                          | 役割                                                                    |
| ------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------- |
| `tools/reference_trainer/include/kadoka/training/trainer_contract.hpp`                                        | 契約の型と関数の宣言                                                            |
| `tools/reference_trainer/src/trainer_contract.cpp`                                                            | 検査、変換、検証の実装                                                           |
| `tests/trainer_contract_test.cpp`                                                                             | 分離、出所、写像、checkpoint 復元、検証、系統名の検査                                      |
| `tools/reference_trainer/include/kadoka/training/trainer_manifest.hpp`、`src/trainer_manifest.cpp`             | Raw / Integrated 向け manifest の作成                                      |
| `tests/trainer_manifest_test.cpp`                                                                             | manifest の層、config、hash、学習率の再読込、不正入力の拒否                               |
| `tools/ai_technique/include/kadoka/ai_technique/learning_updates.hpp`                                         | 系統別の純粋な更新式（TD、n-step、TD(lambda)、方策、Q、advantage 重み、自己対局、蒸留、多課題、アンサンブル） |
| `tests/kadoka_ai_technique_learning_updates_test.cpp`                                                         | 上記の手計算、合成データ、拒否                                                       |
| `tools/ai_technique/include/kadoka/ai_technique/layer_update_contract.hpp`                                    | Raw / Integrated の更新契約（型と入出力）。式は `learning_updates.hpp` を使う           |
| `tests/kadoka_ai_technique_layer_update_contract_test.cpp`                                                    | 上記の手計算、式の一致、合成データ、拒否                                                  |
| `tools/family_learner/`（`include/kadoka/training/family_learner.hpp`、`src/family_learner.cpp`、`src/main.cpp`） | 系統別の学習器、テンプレート登録、CLI                                                  |
| `ui/learner/`、`tools/ui_server/serve.py`                                                                      | 学習器を選んで学習を起動する画面と API                                                 |
| `tests/family_learner_test.cpp`、`tests/ui_learner_test.py`                                                    | 上記の試験                                                                 |

## 関連

- 親: [学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)
- 関連Issue: [#211](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/211)
