# Pure / Reference AI の共通契約 v1

- 目的: 名前なしの Pure / Reference AI を、Technique ごとに同じ規則で作り、`ParticipantRegistry` に登録してリーグで比較できるようにする共通契約を定めます。
- 状態: 設計案（Issue #317）。既存の `ParticipantRegistry` の I/F は変えません。C++ の manifest 検証と保存は後続の実装単位です。
- 最終確認日: 2026-12-23
- 承認: 未承認（主担当の判断待ち）

> 要約: Pure / Reference AI は、公式名を持たない「1つの Technique を単独で動かす参照個体」です。Registry には従来どおり `kind`、`family`、`layer`、`model_id`、`model_version`、3つの設定 hash で登録し、Pure / Reference 固有の情報（層、学習の有無、来歴、helper の一覧）は、Registry の外の Technique manifest に保存します。登録時は、`pure_` の family 接頭辞、`raw` 層、Minimal / Reference / Tuned Pure の層、学習の判定を検査します。学習の有無は「機械学習かどうか」ではなく、対局結果や経験で振る舞いや数値が変わる仕組みかどうかで決めます。

この文書は、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md) と [Preset と公式 AI の契約](PRESET_CONTRACT_V1.md) の間を埋めます。個々の Technique の内容は、[名なし手法単体 AI の設計](../development/PURE_REFERENCE_AI_DESIGN.md) と [名なし手法単体 AI の構築キュー](../development/PURE_TECHNIQUE_AI_QUEUE.md) に書きます。

## 用語

| 用語        | 意味                                                                                                      |
| --------- | ------------------------------------------------------------------------------------------------------- |
| Pure AI   | 公式名を持たない、1つの Technique を単独で評価する個体の区分です。対象の総称で、family は `pure_` で始めます。                                   |
| Reference | Pure AI の層の1つで、その Technique の標準的で妥当な実装です。Pure AI の区分の中に含まれます。                                           |
| Technique | 探索、学習、評価などの一般的な手法（例: Alpha-Beta、Flat Monte Carlo、Novelty Search）です。ID は `technique_id` で表し、表示名は使いません。   |
| 層         | Minimal（最小構成で思想を確認）、Reference（標準的な妥当な実装）、Tuned Pure（Technique の範囲内で自動または手動の tuning を行った強い Pure 版）の3つです。 |
| helper    | ゲームを動かすために必ず使う部品です。Game Adapter、合法手生成、最低限の探索と model の基盤に限ります。                                           |
| 学習        | 対局結果や経験によって振る舞いや数値が変わる仕組みを持つ、または、その仕組みで求めた数値を使う個体です。                                                    |

Pure AI は、論文どおりの完全再現や、他の要素をまったく使わないことを意味しません。helper は manifest に明記し、外しても評価できる（ablation 可能な）状態を必須にします。

## 区分の判定

| 判定項目   | 値                                      | 判定の基準                                       | 記録場所                                    |
| ------ | -------------------------------------- | ------------------------------------------- | --------------------------------------- |
| 区分     | `pure_reference`                       | 名なしの Technique 単体 AI であること。公式名や複合構成を持たないこと。 | manifest の `class`                      |
| 層      | `minimal` / `reference` / `tuned_pure` | 上の層の定義どおり。                                  | manifest の `level`、search 設定 hash の入力   |
| 学習     | `none` / `offline` / `online`          | 下の「学習の判定規則」で決める。                            | manifest の `learning`、Registry の `kind` |
| helper | 列挙した部品の一覧                              | 使う helper の名前とバージョン。                        | manifest の `helper_components`          |
| 無効化    | 列挙した部品の一覧                              | 無効にした部品（他の Technique や複合部品など）。              | manifest の `disabled_components`        |

Pure AI と公式 AI の区別は、名前の有無と層で決めます。公式 AI は複数の Technique を統合できますが、Pure AI は1つの Technique に限ります。

## 学習の判定規則

学習の有無は、「機械学習を使うか」では決めません。Issue の意図に従い、次のどれかに当てはまる場合を学習とします。

| `learning` | 定義                                                                | 例                                            | Registry の `kind` |
| ---------- | ----------------------------------------------------------------- | -------------------------------------------- | ----------------- |
| `none`     | 固定のルール、手作業で決めた定数、探索だけで動き、対局結果や経験で数値が変わらない。                        | 固定評価関数の Alpha-Beta、手で決めた重みの Flat Monte Carlo | `classical`       |
| `offline`  | 対局記録、自己対局、データから数値を求め（自動 tuning を含む）、その結果を checkpoint として固定して評価する。 | 対局結果で重みを自動 tuning した Tuned Pure、学習済み model   | `experimental`    |
| `online`   | 対局中または リーグ中に、対局結果や経験で数値や振る舞いが変わる。                                 | Novelty Search を使う継続学習、履歴を使う Episodic Memory | `experimental`    |

- 手作業の tuning で決めた定数だけを使う個体は `none` です。
- 自動 tuning の結果を使う個体は、checkpoint や定数表の由来にかかわらず `offline` です。
- 学習の有無を判定できない場合は `offline` とし、理由を manifest の `learning_note` に書きます（#317）。

## Registry への写像

Registry の I/F（`Participant`、`ParticipantRegistry`、`participant_id()`、`validate_participant()`、`serialize_registry()`、`deserialize_registry()`）は変えません。Pure / Reference の情報は Registry に新しい field として追加せず、manifest に保存します。

| Registry の field           | Pure / Reference の値                                        | 規則                                                                                               |
| -------------------------- | ---------------------------------------------------------- | ------------------------------------------------------------------------------------------------ |
| `kind`                     | `none` は `classical`、`offline` と `online` は `experimental` | 学習の判定規則に従う。`external` は使わない。                                                                     |
| `family`                   | `pure_<technique_id>`                                      | `pure_` で始まる ASCII token。公式 AI の family に `pure_` を使わない。                                         |
| `layer`                    | `raw`                                                      | `integrated` と `full` は使わない。複合構成は公式 AI の層に属する。                                                   |
| `model_id`                 | モデルの ID、またはモデル不要の `none`                                   | 空にしない。checkpoint の ID を使う（`none` は ASCII token として扱う）。                                           |
| `model_version`            | 実装の版（`implementation_version`）、または checkpoint の版           | 空にしない。                                                                                           |
| `search_config_hash`       | 探索と Technique の設定の hash                                    | 入力に `technique_id`、`level`、`helper_components`、`disabled_components`、`learning`、技法の params を含める。 |
| `orchestrator_config_hash` | オーケストレーターを使わない固定 map の hash                                | Pure AI は orchestrator を使わないため、固定の `none` map を入力にする（SEESAW と同じ規則）。                              |
| `time_control_config_hash` | 持ち時間と推論予算の hash                                            | `inference_budget` と時間制御の設定を入力にする。                                                               |
| `id`                       | `participant_id()` の結果                                     | 既存の規則のまま。層や学習は `search_config_hash` に入るため、それぞれが違う個体は違う ID になる。                                   |

## 登録規則

1. 登録は、`validate_participant()` と `ParticipantRegistry::register_participant()` の既存の検査を通すことを前提にします。
2. 1個体は、`technique_id`、`level`、`learning`、`model_id`、`model_version`、3つの設定 hash の組で一意に決まります。同じ組の再登録は既存の重複拒否に従います。
3. `level` と `learning` のどちらかが違えば、別の個体として登録します。表示名は ID に使いません。
4. 比較のための control 個体（同じ base architecture で、Technique を使う場合と使わない場合）は、manifest の `control_of` に対象の ID を書いて登録します。
5. 既存の Pure / Reference 登録（SEESAW、SAKEYOI、名なし手法単体 AI の 474〜489）は、形式を変えずに有効のままにします。manifest は後から付与し、不足の項目は `unrecorded` と書きます（#317）。
6. Pure AI の登録は、manifest が無い個体を拒否します。ただし、既存の登録の移行期間中は警告にとどめ、期限を決めてから拒否に変えます（#317）。

## Technique manifest（必須項目）

manifest は `kadoka.technique_manifest.v1` の文書で保存し、Registry の ID を key にします。最低限、次の項目を持ちます。

| 項目                           | 内容                                       |
| ---------------------------- | ---------------------------------------- |
| `participant_id`             | Registry の個体 ID（`sha256:` 付き）            |
| `technique_id`               | 安定した手法 ID（表示名ではない）                       |
| `class`                      | `pure_reference`                         |
| `level`                      | `minimal`、`reference`、`tuned_pure` のいずれか |
| `implementation_version`     | 実装の版                                     |
| `game`                       | 対象のゲーム（shogi など）                         |
| `model_backend`              | model と backend の参照（使わない時は `none`）       |
| `helper_components`          | 使う helper の名前と版                          |
| `disabled_components`        | 無効にした部品の一覧（ablation の記録）                 |
| `training_source`            | 学習の入力（対局、自己対局、データセットの ID）。学習しない時は `none` |
| `learning` と `learning_note` | 学習の判定と、その理由                              |
| `checkpoint`                 | checkpoint の ID と hash（無い時は `none`）      |
| `compute_class`              | 計算の区分（#317 で決めるまでの仮の値は `unrecorded`）     |
| `inference_budget`           | 推論の予算（時間、ノード数など）。仮の値は #317               |
| `random_settings`            | seed と決定性の設定                             |
| `lineage`                    | 論文または参照実装の出典                             |
| `control_of`                 | control 個体の場合の対象 ID（無い時は `none`）         |

## Dataset の来歴

Pure AI が生成した対局は、Dataset の出所を次の値で残します。

- `source_family = technique_reference`
- `technique_id`
- 実装と設定の hash（`search_config_hash` と同じ値）

この値により、後から「どの手法の対局で学習したか」を追跡できます。

## 公平な比較

「Technique の効果」と「model や計算量の効果」を分けるため、比較は次の条件を揃えた control で行います。

- 同じ base architecture
- 同じ dataset の量
- 同じ学習の計算量
- 同じ推論時間（`inference_budget`）
- 同じ hardware

揃えられない項目は manifest の `learning_note` か `compute_class` に書き、比較の表で注記します。

## 既存のI/Fとの互換

- `ParticipantKind`、`LayerType`、`Participant`、`ParticipantRegistry` のメソッドと、保存形式 `kadoka.participant_registry.v1` の列構成は変えません。
- 新しい区分を `ParticipantKind` に追加する案は、保存形式の検査と既存の呼び出し側に影響するため退けました。
- 新しい field を `Participant` に追加する案は、既存の初期化と保存形式を壊すため退けました。manifest を別に持つ案を採ります。

## 仮の値と未決事項

- `compute_class` の区分名と `inference_budget` の既定値は、#317 で決めるまで仮の値とします（#317）。
- 既存の登録に manifest を付ける期限は、#317 で決めます（#317）。
- manifest の保存形式（`kadoka.technique_manifest.v1`）の C++ 実装と検証は後続の単位とします（#317）。

## 対象 Issue への適用

- #205 配下の Technique、#302 の Preset / Template は、この契約の `technique_id`、`level`、`learning` を使って登録します。
- #402〜#436 などの候補は、この契約を前提にします。学習の判定は、上の規則を基準にします。
- 完了条件のうち、初期の Pure AI batch の League 投入、Pure と公式 AI の比較 dashboard、regression monitoring は後続の単位です（#317）。
