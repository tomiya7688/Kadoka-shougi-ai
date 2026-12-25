# 学習ファミリの共通 Trainer 契約（v1）

- 目的: TD・Policy・Value・Offline RL・Distillation など学習の系統を、同じ契約（観測された手と教師の分離、出所、共通設定、checkpoint、検証）で扱えるように定めます。
- 状態: 一部実装（契約、軽量 reference 実装、Raw / Integrated 向け manifest の作成、#205 の共通 Trainer I/F への接続、系統別の更新式（合成データで試験）はテスト付き。実データの学習本体、model・checkpoint の命名規則は未実装）
- 最終確認日: 2026-12-25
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
- 対象外（未実装）: 系統ごとの学習器、重み付き学習、検証の分割、dataset の登録、model・checkpoint の id と version の命名規則。

## Issue #211 の対象と現在の状態

| 対象（Issue 本文） | 本 v1 での扱い | 状態 |
| --- | --- | --- |
| TD / n-step / TD(lambda) | `LearningFamily::td`、`n_step_td`、`td_lambda` の識別子。更新式は `learning_updates.hpp` | 更新式は実装済み（合成データで試験）。実データの学習本体は学習基盤（#428）待ち |
| Policy / Value / Q | `LearningFamily::policy`、`value`、`q`。方策は `reinforce_logit_update`、Value は `td0_update`、Q は `q_learning_target` と `td0_update` | 更新式は実装済み（合成データで試験）。実データの学習本体は #428 待ち |
| Policy+Value | `LearningFamily::policy_value` | 方策の更新式と Value の更新式を組み合わせる（新しい式は無し）。組み合わせの器は学習基盤待ち |
| Offline RL / advantage-weighted learning | `LearningFamily::offline_rl`。`advantage_weight`（exp(advantage / beta) の上限付き）と `weighted_td0_update` | 重み式は実装済み（合成データで試験）。データセットからの学習本体は #428 待ち |
| Self-play / league learning | `LearningFamily::self_play`。`self_play_outcome_targets`（手番側の視点の結果） | 教師値の作成は実装済み。リーグとの接続は未実装（依存: リーグ学習の Issue） |
| Distillation | `LearningFamily::distillation`。`distillation_gradient`（温度付きの交差エントロピーの勾配） | 勾配は実装済み。教師モデルの読込は未実装（依存: 蒸留の Issue） |
| Multi-task / curriculum | `LearningFamily::multi_task`。`multi_task_loss`（課題ごとの重み付き和） | 損失の和は実装済み。カリキュラムの進行は未実装（依存: カリキュラムの Issue） |
| Ensemble | `LearningFamily::ensemble`。`ensemble_predict`（平均）と `ensemble_member_update`（ブートストラップの採用付き） | 更新式は実装済み。メンバーの管理と保存は未実装（依存: アンサンブルの Issue） |
| 軽量 reference implementation | `LinearSgdTrainer`（[学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)） | 実装済み（テスト: `reference_trainer_test`） |

## 共通要件の対応

| 要件 | 実装 | テスト |
| --- | --- | --- |
| observed action と teacher target の分離 | `TrainingRecord::observed_action` と `teacher_target`。学習には `teacher_target` だけを使う | `trainer_contract_test`（分離、空の observed action の拒否） |
| source strength / confidence / relabel 履歴 | `source_strength`、`confidence`（0 以上 1 以下）、`relabel_history`（空要素の拒否） | `trainer_contract_test`（範囲外と空要素の拒否） |
| checkpoint / resume | `to_checkpoint_compatibility`、`to_reference_config`。復元は `LinearSgdTrainer::restore_state` | `trainer_contract_test`（契約経由の復元が一致、別の設定の拒否） |
| Raw / Integrated への接続 | `make_trainer_manifest`。共通設定を `to_manifest_config` で manifest の config へ写し、`validate_manifest` で検査する | `trainer_manifest_test`（Raw・Integrated の作成、hash の一致と種による変化、学習率の再読込、full と不正参照の拒否） |
| validation | `validation_mse`（学習に使わない記録で評価する） | `trainer_contract_test`（手計算との一致、空の拒否） |
| seed | `TrainerContractSpec::seed` を学習器の設定へそのまま写す | `reference_trainer_test`（同じ種で決定的） |
| dataset provenance | `DatasetProvenance`（`dataset_version`、`source_id`）。空を拒否 | `trainer_contract_test` |

## 契約の型

| 型・関数 | 役割 | 宣言の場所 |
| --- | --- | --- |
| `LearningFamily`、`learning_family_name` | 学習の系統と識別名 | `tools/reference_trainer/include/kadoka/training/trainer_contract.hpp` |
| `TrainingRecord`、`DatasetProvenance` | 学習1件と出所 | 同上 |
| `TrainerContractSpec` | 共通設定 | 同上 |
| `validate_training_record`、`to_training_example` | 学習1件の検査と、学習器へ渡す形への変換 | 同上（実装: `tools/reference_trainer/src/trainer_contract.cpp`） |
| `validate_contract_spec`、`to_reference_config`、`to_checkpoint_compatibility` | 共通設定の検査と写像 | 同上 |
| `validation_mse` | 検証の平均二乗誤差 | 同上 |
| `to_manifest_config`、`make_trainer_manifest` | 共通設定から manifest の config を作り、Raw / Integrated の manifest を検証付きで作る | `tools/reference_trainer/include/kadoka/training/trainer_manifest.hpp`（実装: `tools/reference_trainer/src/trainer_manifest.cpp`） |

- CMake: `kadoka_shogi_reference_trainer` に `trainer_contract.cpp` と `trainer_manifest.cpp` を含め、`kadoka_shogi_best_manifest` へリンクします。テストは `trainer_contract_test`、`trainer_manifest_test`（CTest 名も同じ）です。

## 不正入力の扱い

| 入力 | 扱い |
| --- | --- |
| 特徴量の数が違う、値が有限でない | `invalid_argument` |
| `observed_action` が空 | `invalid_argument` |
| `teacher_target` が有限でない | `invalid_argument` |
| `source_strength` / `confidence` が 0 以上 1 以下でない | `invalid_argument` |
| `relabel_history` に空の要素がある | `invalid_argument` |
| `dataset_version` / `source_id` が空、`config_hash` が空 | `invalid_argument` |
| `feature_count` が 0、`learning_rate` が正の有限値でない | `invalid_argument` |
| 検証の記録が空 | `invalid_argument` |
| checkpoint の識別子が一致しない | `runtime_error`（`LinearSgdTrainer::restore_state` の仕様） |

## #205 の共通 Trainer I/F への接続（#211 の継続）

Issue #205 の `TrainerLike`（`tools/ai_technique/include/kadoka/ai_technique/contract.hpp`）に学習ファミリを載せます。宣言は `tools/ai_technique/include/kadoka/ai_technique/learning_family.hpp` にあります。

| 型・関数 | 役割 |
| --- | --- |
| `LearningFamily`、`learning_family_name`、`learning_family_from_name`、`kLearningFamilies` | 学習の系統（12 種）と名前の相互変換。Issue の一覧の curriculum は multi_task に含める |
| `TeacherAnnotation` | 教師値の出所の強さ、確からしさ、付け替え履歴、出所の識別子 |
| `validate_teacher_annotation`、`teacher_weight` | 付加情報の検査と、重みの積（source_strength × confidence。重み付き学習の器が使う） |
| `LearningRecord<Move>` | #205 の `Experience` と付加情報の組。観測された手は `experience.move`、教師値は `experience.outcome` |
| `LearningFamilyConfig`、`validate_learning_family_config` | 系統、#205 の `TrainingConfig`、dataset の版。空の版と比率の違反を拒否 |
| `validate_learning_records` | 教師値の無い記録と付加情報の違反を拒否 |
| `checked_learning_train`、`checked_learning_evaluate` | 検査後に #205 の `checked_train`、`checked_evaluate` へ渡す |
| `MeanOutcomeTrainer` | `TrainerLike` を満たす軽量 reference。教師値の平均を学び、平均二乗誤差（`mse`）で検証する |

- 観測された手と教師の分離: 学習と検証は `outcome`（教師値）だけを使います。`move` を変えても学習結果と checkpoint は変わりません（`kadoka_ai_technique_learning_family_test`）。
- 付加情報（source_strength、confidence、relabel_history）は記録に残します。`MeanOutcomeTrainer` は重みを使わず、重み付き学習の器の Issue で使います（依存先）。
- checkpoint は `kadoka-mean-outcome-v1` の見出し、平均、件数の 1 行 2 項目です。見出しが違えば `runtime_error`、未学習で書けば `logic_error` です。
- 試験: `kadoka_ai_technique_learning_family_test`（系統名の往復、付加情報の既定と拒否、手計算の平均 0.4 と検証 mse 0.18、checkpoint の往復、拒否の各経路）。

### #211 の決定（継続の経緯、既定値、退けた案）

- 枝の選択: `origin/claude/ai-issue-211-*` のうち、main より先行し最も新しいのは `claude/ai-issue-211-cont-1798030000`（2026-12-24 最終更新。3 コミット先行）でした。他の `w126`・`w210n`・`w70` は 2026-12-23 の作業で、先行 1 から 2 コミットでした。最新の枝を選び、その上で main を取り込みました（既に最新）。
- 依存の取り込み: #205 の共通 Trainer I/F は `origin/claude/ai-issue-205-cont-1798200000` にあり、main の上の 2 コミットでした。依存先を先に使うため、この枝へ取り込みました（衝突なし）。
- 既定値（すべて #211 仮）: `source_strength` と `confidence` の既定は 0.5。1.0 は出所の未検証な教師を全面的に信じるため退けました。0.0 は重みが 0 になり学習に一切使われないため退けました。`source_id` は既定で空にし、付け忘れを検査で拒否します。
- 系統の数: Issue の一覧を 12 系統に畳みました（curriculum を multi_task に含める）。系統ごとの識別子を増やす場合は `learning_family_name` と `kLearningFamilies` を同時に変えます。
- 学習率や学習の規模の値は、この v1 では定めていません（学習は実行していません）。

## 系統別の更新式（#211）

依存しない純粋な更新式を `tools/ai_technique/include/kadoka/ai_technique/learning_updates.hpp` に置きます。学習の本体（実データの読込と長時間の学習）は学習基盤（#428）待ちのため作りません。割引率・学習率・温度・beta などは呼び出し側が指定し、この層は既定値を持ちません。

| 関数 | 式 | 検査 |
| --- | --- | --- |
| `td0_target`、`td0_update` | target = reward + discount × next_value、value' = value + step_size × (target − value) | 割引率は [0, 1]、学習率は (0, 1] |
| `weighted_td0_update` | 学習率 × 重み（[0, 1]。source_strength × confidence を想定）で `td0_update` と同じ式。重み 0 は変更なし | 重みは [0, 1] |
| `n_step_return` | G = Σ discount^k × reward_k + discount^n × bootstrap_value | 報酬の列は空でない |
| `td_lambda_targets` | G[t] = r[t] + γ((1 − λ) V[t+1] + λ G[t+1])、G[n] = V[n] から後ろ向き | values は rewards より 1 つ多い、λ は [0, 1] |
| `q_learning_target` | target = reward + γ max(Q(next)) | 行動価値の列は空でない |
| `softmax`、`reinforce_logit_update` | logits'[i] = logits[i] + lr × advantage × (1[i = a] − p[i]) | 添字は範囲内、学習率は正 |
| `advantage_weight` | w = min(exp(advantage / β), max_weight) | β と上限は正 |
| `self_play_outcome_targets` | 手ごとに符号が交互に変わる結果（先手視点の結果 × ±1） | 結果は [-1, 1] |
| `distillation_gradient` | g[i] = (softmax(s / T)[i] − softmax(t / T)[i]) / T | 温度は正、長さは同じ |
| `multi_task_loss` | Σ weights[k] × losses[k] | 重みは 0 以上 |
| `ensemble_predict`、`ensemble_member_update` | 平均、採用（included）されたメンバーだけ TD(0) 式で更新 | 予測は空でない |

- 試験: `kadoka_ai_technique_learning_updates_test`。手計算との一致、合成データ（一定の教師値への収束、2 腕バンディットで報酬の腕の確率が 0.9 超）、拒否の各経路。
- 試験で使う学習率 0.1・0.5、有利さ 2.0、重み 0.5 などは手計算用の値です（#211 仮）。実験の規模の値は実験計画で定めます。
- 重み付き学習: `source_strength × confidence` を `weighted_td0_update` と `reinforce_logit_update` の advantage へ掛けて使います。損失の全体式（系統ごとの組み合わせ）は学習基盤の実験で確定します。
- 未実装（依存先）: TD(lambda) の適格度トレースによる逐次更新、Self-play のリーグ登録、Distillation の教師モデルの読込、Multi-task のカリキュラムの進行、Ensemble のメンバー管理と保存、Offline RL のデータセットからの学習本体（いずれも #428 と各 Issue）。

## 未実装（依存先）

- Raw / Integrated への接続（仕様不足）: manifest の作成は実装済みです。ただし model と checkpoint の id と version の付け方（命名規則）と、manifest の `package_version` の決め方は、設計書に定義がありません。この v1 では呼び出し側が値を渡し、契約は空でないことだけを検査します。命名規則の既定値は [Kadoka Best Manifest v1](../ai/KADOKA_BEST_MANIFEST_V1.md) の「学習器由来の参照の既定値」に定めました（#211。理由と退けた案も同じ節にあります）。
- manifest の config の key（`trainer_family`、`feature_count`、`learning_rate`、`seed`、`trainer_config_hash`、`dataset_version`）は v1 の仮決めです（#211）。Issue 本文に指定がないため、変更するときは本書と tests/trainer_manifest_test.cpp を更新します。
- 重み付き学習: 更新式（`weighted_td0_update`、advantage への掛け算）は実装済みです。`LinearSgdTrainer` と `MeanOutcomeTrainer` は重みを使いません（既存の Trainer は変えていません）。
- 系統ごとの学習器: 更新式は `learning_updates.hpp` に実装済みです。実データでの学習本体、リーグ、教師モデルの読込、カリキュラム、アンサンブルの管理は未実装です（依存: #428 と各 Issue）。
- 検証の分割と dataset の登録: 学習と検証の分割は呼び出し側の責務です（依存: [Dataset Registry v1](DATASET_REGISTRY_V1.md) と [Dataset Splitter v1](DATASET_SPLITTER_V1.md) の接続）。

## 仕様不足（#211）

Issue #211 の本文には次の値・規則の指定がありません。この v1 では推測で確定せず、仮の既定値として置き、変更の手順を残します。

| 項目 | 現在の扱い（仮） | 確定に必要な情報 |
| --- | --- | --- |
| model・checkpoint の id と version の命名規則 | [Kadoka Best Manifest v1](../ai/KADOKA_BEST_MANIFEST_V1.md) の「学習器由来の参照の既定値」に仮に定めた（#211） | 命名規則の正式な決定 |
| manifest の `package_version` の決め方 | 呼び出し側が値を渡し、空でないことだけを検査（#211） | 版の付け方の規則 |
| manifest の config の key（`trainer_family` など 6 項目） | v1 の仮決め（#211）。変更時は本書と `tests/trainer_manifest_test.cpp` を同時に更新 | 正式な key 名の一覧 |
| `source_strength` と `confidence` の既定値 0.5 | 仮（#211）。1.0 と 0.0 は退けた（理由は「#211 の決定」節） | 出所ごとの強さの基準 |
| 重み付き学習の損失式 | 更新式は実装（`weighted_td0_update`）。全体の損失式は未確定（#211） | 系統ごとの組み合わせの実験（#428） |
| 系統ごとの更新式 | 純粋な式は実装済み（合成データで試験）。学習の本体は未実装（#211） | 学習基盤（#428） |
| 学習率・学習の規模の値 | 未定義。学習は実行していない（#211） | 実験計画 |
| 学習と検証の分割 | 呼び出し側の責務（#211） | Dataset Splitter の接続 |

### Raw / Integrated の更新契約（#211 の実装範囲と残り）

- 実装範囲（依存しない部分）: `tools/ai_technique/include/kadoka/ai_technique/layer_update_contract.hpp` に、2 層の入出力の型と `raw_update`、`integrated_update` を置きます。式は `learning_updates.hpp` の `weighted_td0_update`、`ensemble_predict`、`ensemble_member_update` だけを使い、新しい式は作りません。
  - Raw: 単一の評価値を、`teacher_target` と重み（`source_strength` × `confidence` を想定）で教師値へ近づけます。重み 1 なら `td0_update` と一致します。
  - Integrated: 構成要素（component）の組の評価値を、採用された要素だけ更新します。予測は更新前の平均です。採用されない要素は値を変えません。
- 仮の定義（#211。Issue 本文に指定がないため推測しない）: Raw は単一の学習器、Integrated は構成要素の組とします。層名は manifest の `raw`、`integrated` と同じ綴りです。
- 試験: `kadoka_ai_technique_layer_update_contract_test`（手計算、Raw と `td0_update` の一致、採用されない要素の不変、合成データの収束、層名、拒否の各経路）。
- 残り（依存先または未決定）:
  - 構成要素ごとの重み（現在は全要素で共通の重み）の規則は未決定です。
  - 方策（論理値）の Raw / Integrated の更新は未実装です（`reinforce_logit_update` と合わせる規則が未定）。
  - Integrated の構成要素の管理・保存、manifest への層ごとの接続の既定値は未実装です（依存: #428 と既存の manifest 節）。
  - 学習本体（実データ）と Game Adapter（#208）への接続は、依存のため含みません。

## 実装の配置

| ファイル | 役割 |
| --- | --- |
| `tools/reference_trainer/include/kadoka/training/trainer_contract.hpp` | 契約の型と関数の宣言 |
| `tools/reference_trainer/src/trainer_contract.cpp` | 検査、変換、検証の実装 |
| `tests/trainer_contract_test.cpp` | 分離、出所、写像、checkpoint 復元、検証、系統名の検査 |
| `tools/reference_trainer/include/kadoka/training/trainer_manifest.hpp`、`src/trainer_manifest.cpp` | Raw / Integrated 向け manifest の作成 |
| `tests/trainer_manifest_test.cpp` | manifest の層、config、hash、学習率の再読込、不正入力の拒否 |
| `tools/ai_technique/include/kadoka/ai_technique/learning_updates.hpp` | 系統別の純粋な更新式（TD、n-step、TD(lambda)、方策、Q、advantage 重み、自己対局、蒸留、多課題、アンサンブル） |
| `tests/kadoka_ai_technique_learning_updates_test.cpp` | 上記の手計算、合成データ、拒否 |
| `tools/ai_technique/include/kadoka/ai_technique/layer_update_contract.hpp` | Raw / Integrated の更新契約（型と入出力）。式は `learning_updates.hpp` を使う |
| `tests/kadoka_ai_technique_layer_update_contract_test.cpp` | 上記の手計算、式の一致、合成データ、拒否 |

## 関連

- 親: [学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)
- 関連Issue: [#211](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/211)
