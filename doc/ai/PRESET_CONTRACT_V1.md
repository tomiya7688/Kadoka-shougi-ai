# Preset と公式 AI の契約（設計案）

- 目的: 一般的な AI 手法を Preset として誰でも選び、組み合わせ、学習し、保存できる契約を定めます。
- 状態: 一部実装済み（Issue #302）。manifest、checkpoint、Preset カタログ、公式 AI の分離、参考 Preset、custom AI の AI Pool 登録、CLI、config ファイル読込、GUI の Preset 選択画面、GUI の選択結果から custom AI を作る処理、Preset から学習テンプレートを Trainer v1 の入口で実行する経路（CLI の train）を実装済みです。全手法の Preset 登録は未達です（手法ごとの Issue で追加します）
- 最終確認日: 2026-12-20

> 要約: AI 手法は、特定の名前付き公式 AI に閉じ込めず、Technique（一般的な手法）と Preset（設定を含む名前付きの部品）として提供します。名前付きの公式 AI（賢者メリースライム、願いの大樹など）は、Preset を組み合わせた個体として扱い、Preset の実装には依存させません。学習が必要な Preset は未学習の状態から学習でき、checkpoint の保存、読み込み、リセットができます。

この文書の日本語版が正本です。

## 二層構造

| 層                  | 例                                                                                                          | 誰が使えるか                                |
| ------------------ | ---------------------------------------------------------------------------------------------------------- | ------------------------------------- |
| Technique / Preset | Alpha-Beta、MCTS / PUCT、MuZero / World Model、CFR / Deep CFR、NNUE、Transformer、Distillation、Quality-Diversity | 誰でも選択、組み合わせ、学習、保存ができる                 |
| Named Official AI  | 賢者メリースライム、願いの大樹、まだない世界                                                                                     | Kadoka が特定の思想で強さを追求し、継続してチューニングする公式個体 |

- Technique ID と Official AI ID は分けます。
- 公式 AI は、複数の Preset や component を組み合わせてよいです。
- Preset は、名前付きの公式 AI の内部実装に依存しません。
- 「まだない世界」を選ばないと World Model が使えない設計にはしません。World Model は誰でも使え、「まだない世界」はそれを主軸にして強さを追求した公式 AI です。

## Preset の manifest

各 Preset は、次の項目を manifest に持ちます。

| 項目                    | 内容                                                                     |
| --------------------- | ---------------------------------------------------------------------- |
| id                    | Technique ID（公式 AI の ID とは別）                                           |
| version               | Preset の版                                                              |
| kind                  | `technique`（一般的な手法）または `official_reference`（公式 AI の設定から書き出した参考 Preset） |
| compatible_games      | 対応するゲーム                                                                |
| required_capabilities | アダプタに必要な機能（合法手の列挙、局面の表現など）                                             |
| learning              | `none`（学習なし）、`trainable`（学習が必要。未学習の状態から始められる）、`fixed`（学習済みのみ）          |
| config                | 軽量の既定値。重い設定は任意の追加 config として分ける                                        |

実装は `ai_package/include/kadoka/ai_package/preset_manifest.hpp` と `ai_package/src/preset_manifest.cpp` にあり、テストは `tests/ai_package_preset_manifest_test.cpp` です。schema 名は `kadoka.preset_manifest`、schema の版は JSON の `schema_version` で、1 のみを受け付けます（Preset の版を表す `version` とは別の項目です）。検証規則は次のとおりです。`id` は空でなく、英小文字・数字・ハイフン・アンダースコアのみを使います。`kind` は `technique` と `official_reference`、`learning` は `none`・`trainable`・`fixed` のいずれかだけを許可します。`compatible_games` は1件以上必要で、各要素は空でないことを確かめます。`version` は空でなく、`required_capabilities` の各要素も空ではありません。`config` はJSONオブジェクトとして元の文字列のまま保持します。未知の項目と未対応の版は拒否します。不備は問題の一覧（場所と種類つき）と一緒に例外として通知します。

## 操作

- 作成: Preset を選び、設定を指定して AI を作ります。GUI、CLI、config のいずれからでも行えます。
- 学習: `learning` が `trainable` の Preset は、未学習の状態から学習できます。
- 保存、読み込み、リセット: checkpoint を保存し、読み込み、初期状態に戻せます。
- 組み合わせ: 複数の Preset を組み合わせた custom AI を作り、AI Pool へ登録できます（USER_REGISTERED_LEAGUE_V1 の登録の流れに従います）。

## Checkpoint（保存、読み込み、リセット）

Preset の checkpoint は、既存の Training Checkpoint v1 と Checkpoint Manager の上に載せます。checkpoint の形式（v1）は変えません。Preset 固有の情報は、checkpoint と同じディレクトリに置く付随の Preset 記録（`preset_record.json`）に書きます。

### 付随の Preset 記録

| 項目             | 内容                                                                                            |
| -------------- | --------------------------------------------------------------------------------------------- |
| preset_id      | Technique ID                                                                                  |
| preset_version | Preset の版                                                                                     |
| config_hash    | config の hash。Training Checkpoint v1 の training_config_hash と一致させる                            |
| origin         | `official`（公式 AI）、`official_reference`（公式 AI の設定から書き出した参考 Preset）、`user`（利用者が作った Preset）のいずれか |
| lineage        | 系統の番号（reset のたびに増えます）                                                                         |

### 保存、読み込み、リセット

| 操作    | 内容                                                                                                                                          |
| ----- | ------------------------------------------------------------------------------------------------------------------------------------------- |
| save  | 学習が 1 回以上進んだ状態だけを保存します。学習前（未学習の初期状態）の save は拒否します。保存時に Preset 記録も書きます。                                                                      |
| load  | 読み込み時に、preset_id と preset_version、config_hash、origin を Preset 記録と照合し、一致しない場合は拒否します。                                                         |
| reset | 現在の系統を捨てず残し、lineage の番号を 1 つ増やして新しい系統を始めます。新しい系統は、新しいディレクトリで、新しい CheckpointManager を使います。latest と best は系統ごとに別々に管理されるため、古い系統の値と比べることはありません。 |

- `learning` が `none` の Preset は save、reset の対象外です。`fixed` の Preset は学習済みの checkpoint だけを読み込み、reset はできません。
- 参考 Preset の checkpoint は、origin を `official_reference` として記録します。公式 AI の checkpoint と混ざらないように、ディレクトリを分けます。

### 保存先の名前空間

| 出自          | ディレクトリ                                  |
| ----------- | --------------------------------------- |
| 公式 AI       | `<root>/official/<ai_id>/lineage-<n>/`  |
| 利用者の Preset | `<root>/users/<preset_id>/lineage-<n>/` |

- 利用者の Preset は `official/` へ書けません。書き込み先のパスを、origin と照合して検査します。
- 参考 Preset の書き出し先は `users/` 配下です。公式 AI の checkpoint と、同じディレクトリを共有しません。
- 保存と読み込みの権限は、AI Package の manifest の filesystem 宣言に従います。

関連: [Training Checkpoint v1](../training/TRAINING_CHECKPOINT_V1.md)、[Checkpoint Manager](../training/CHECKPOINT_MANAGER_V1.md)

## Preset カタログと公式 AI の分離（実装済み）

実装は `tools/preset_catalog/`（`kadoka/preset_catalog/preset_catalog.hpp`）、テストは `tests/preset_catalog_test.cpp` です。

- `PresetCatalog` は `kind: technique` の Preset だけを Technique ID で登録します。公式 AI の型を参照しません。
- `OfficialAiCatalog` は公式 AI を `official-` で始まる ID で登録し、Technique ID と衝突する名前を拒否します。部品は `PresetCatalog` に存在する Technique ID だけを参照できます（依存は公式 AI から Preset への一方向）。
- `find_compatible(game, adapter_capabilities)` で、対応ゲームと必要機能を満たす Preset を絞り込めます。
- 軽量の既定値は manifest の `config`、重い追加設定は `PresetEntry::heavy_config`（任意）です。`resolve_config` で選び、重い設定が無い Preset で heavy を選ぶと拒否します。重い設定は既定値への上書きではなく、config 全体の置き換えです。
- `can_start_training` は `learning` が `trainable` の時だけ真です。未学習の状態では `PresetCheckpointStore::load()` が空を返し、そこから学習を始めて save できます。
- `export_official_reference` は公式 AI を `kind: official_reference` の Preset（ID は `ref_` + 公式 AI ID、版は `ref-1`）として書き出します。公式 AI の版は config の `source_version` に記録するだけで、参考 Preset の版や checkpoint とは別です。checkpoint は `users/` 配下に置かれます。
- `make_custom_participant` は Preset の組み合わせから、AI Pool（`ParticipantRegistry`）へ登録できる個体（kind は experimental、family は `custom`）を作ります。選んだ config（軽量か重いか）が個体 ID に反映されます。`official-` で始まる名前は拒否します。
- CLI は `preset_cli list`、`preset_cli show <id> [--heavy]`、`preset_cli compose <name> <id>...`、`preset_cli select <file>`（GUI の選択結果から custom AI を作り、個体 ID を表示）、`preset_cli train <id> <samples.jsonl> <root> <dataset-version> [--key-mode history_aware|position_only]`（学習テンプレートを1回実行し、checkpoint のパスを表示）です。内蔵カタログは契約の確認用の 2 件（alpha-beta、mcts-puct）だけで、各手法の登録は手法ごとの Issue で追加します（#302）。

## config ファイルと GUI（実装済み）

- config ファイル（JSON）: `load_preset_config` / `load_preset_config_file`（`preset_catalog.hpp`）が読み込みます。形式は `{"schema":"kadoka.preset_config","schema_version":1,"presets":[{"manifest":{...},"heavy_config":{...}}]}` で、`manifest` は上記の Preset manifest そのものです。`heavy_config` は任意のJSONオブジェクトです。未知の項目、schema や版の不一致、manifest 不正、technique 以外、ID 重複、空の presets は `std::invalid_argument` で拒否し、1件でも不正ならカタログは変わりません。CLI は `preset_cli --config <file> list` のように先頭へ指定します。サンプルは `tests/data/preset_config_sample.json`、テストは `tests/preset_catalog_test.cpp` です。
- GUI: `ui/preset_select/`（静的 HTML/JS。`tools/ui_server/serve.py` で配ります）。部品の Preset と設定（lightweight / heavy）を選び、`{"schema":"kadoka.preset_selection","schema_version":1,"name":...,"parts":[{"preset_id":...,"config":...}]}` を出します。名前の規則（`official-` 禁止）、重複、未知の Preset、重い設定が無い Preset の heavy を拒否します。テストは `tests/ui_preset_select_js_test.js` と `tests/ui_preset_select_test.py` です。

## GUI の選択結果から custom AI を作る（実装済み）

- `make_selection_participant`（`preset_catalog.hpp`）は `kadoka.preset_selection` v1 の JSON を検証し、`make_custom_participant` で個体を作ります。schema・版・未知の項目・config の値（lightweight か heavy のみ）を検査します。テストは `tests/preset_catalog_test.cpp`、CLI の確認は `preset_cli_select_test`（`tests/data/preset_selection_sample.json`）です。

## Preset からの学習テンプレート実行（実装済み）

- 入口: `run_preset_training`（`tools/preset_training/include/kadoka/preset_training/preset_training.hpp`）。CLI は `preset_cli train` です。テストは `tests/preset_training_test.cpp`（CTest の `preset_training_test`）です。
- 学習器: 新しい学習器は作らず、Trainer v1（`tools/trainer_v1`）の `add_json_lines`、`load_trainer_checkpoint`、`build_trainer_checkpoint_state` を再利用します。
- 保存: `PresetCheckpointStore` へ save します。出自は `user`、系統は 1、config_hash は `training_config_hash(mode)` です。checkpoint と付随の Preset 記録は既存の save 規則に従います。
- 処理: manifest の learning が `trainable` でなければ拒否します。前回の checkpoint があれば Trainer v1 で復元して続きから学習し、無ければ未学習から始めます。sample を取り込み、取り込みが0件なら拒否します（同じ内容の checkpoint を重ねない）。

判断理由（設計が未定の箇所）:

| 箇所             | 決めたこと                                                               | 理由                                                          |
| -------------- | ------------------------------------------------------------------- | ----------------------------------------------------------- |
| 学習テンプレートの登録    | 登録器は作らず、Preset から Trainer v1 を直接呼ぶ                                  | 登録の設計は #66（Training Template Registry）で決まっていないため、仮の登録器を作らない |
| Preset と学習器の対応 | 学習器の種類（KeyMode）は呼び出し側が指定する                                          | manifest に項目を増やすと schema v1 の変更になるため                        |
| 続きからの学習        | 前回の checkpoint を Trainer v1 の照合（config_hash・dataset_version）つきで復元する | 既存の照合規則を変えないため。dataset_version を変えると拒否される                   |
| 不正な sample     | add_json_lines が全件を検査してから取り込むため、不正行があれば学習器は変わらない                    | 途中までの取り込みを防ぐため                                              |
| 学習器の範囲         | Trainer v1 は経路つき sample の件数・結果の集計で、手法固有の学習（ネットワークの学習など）は含まない        | 手法ごとの学習は手法の Issue で接続する（下記の未実装を参照）                          |

## 未実装（#302）

- 学習テンプレートの登録（training_template_registry）は未実装です（#66）。現状は Preset から Trainer v1 を直接呼びます。
- 手法固有の学習器との接続は未実装です。`mcts-puct` を `train` で実行しても、保存されるのは Trainer v1 の統計であり、MCTS の学習ではありません（#210）。
- 手法ごとの Preset 登録は、内蔵カタログに alpha-beta と mcts-puct の 2 件だけです。次の手法は、対応する Issue で追加します（#302）。
  - MuZero / World Model: #221
  - Gumbel AlphaZero / Gumbel MuZero: #232
  - CFR / CFR+ / Discounted CFR: #229
  - Deep CFR: #230
  - NNUE: #244
  - Transformer / Game Sequence Model: #245
  - Policy Distillation: #241
  - TD / Policy-Value などの学習 family の共通 Trainer: #211

## 公式 AI との関係

- 公式 AI の設定は、参考 Preset（`kind: official_reference`）として書き出せます。
- 書き出した参考 Preset は、公式 AI の checkpoint や version とは区別します。参考 Preset を使っても、公式 AI と同じ強さにはなりません。
- 公式 AI は、Preset を組み合わせた個体として、リーグの参加者の一つになります（SAGE_COMPOSITION_V1、SAGE_STRENGTH_TARGET）。

## 対象外（v1）

- Preset の配布と共有（Model Hub の仕組みに従います）。
- 外部の任意のコードを Preset として実行すること（隔離の設計が決まるまで対象外です）。

## 関連

- 親: [全AI手法を再利用可能なPreset / Templateとして公開する](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/302)（Issue #302）
- 親の Issue: #205。関連: #208〜#211。
- [Trainer v1](../training/TRAINER_V1.md)（学習テンプレートの入口）
- [賢者メリースライムの構成と部品の評価](../specifications/SAGE_COMPOSITION_V1.md)
- [ユーザー登録 AI とユーザーのリーグ](../specifications/USER_REGISTERED_LEAGUE_V1.md)
- [賢者メリースライムの強さの目標](../specifications/SAGE_STRENGTH_TARGET.md)

## 再監査（#505）: 公式個体と preset の照合

- 対象: #302 の preset と、監査済みの公式個体の重複と差分（#302、#505）。監査済みは #358（ノットマイナス）、#359（ダイナミックマシン）、#369（シーソー）の3件です。
- 基準: 実装の容易さは基準にしません（#505）。preset は名前付きの公式 AI の内部に依存しないこと（#302）を、照合の既定の規則とします。
- 状態: 照合の記録です。#205 配下の全数照合と、#302 の preset の追加（下の未実装の一覧）は未完了です（#505、#302）。

### 現行の preset カタログ（照合の対象）

- 内蔵カタログは `alpha-beta` と `mcts-puct` の2件だけです（#302、#210）。
- 他の手法は、各 Issue で追加します（上の「未実装（#302）」の一覧）。

### 照合の結果

| 公式個体 | 手法の部分 | 現行 preset との関係 | 判定 | 根拠 |
| --- | --- | --- | --- | --- |
| ノットマイナス（#358） | 反復深化の αβ 探索（既存）、閾値証明探索（未実装） | `alpha-beta` と重なるのは既存の αβ 探索の部分だけ。閾値証明探索は、探索窓（下限・上限）を受け取る探索で、αβ 探索と別の手法です | 差分あり。閾値証明探索を手法 preset の候補とする | [NOT_MINUS_V1.md](tree/NOT_MINUS_V1.md) の探索の表と未実装の表（#358、#302） |
| ダイナミックマシン（#359） | 1手先読みの Pure、強さガード変種、潜在距離（研究 preset、未実装） | 既存の `alpha-beta` とは重ならない。潜在距離の研究 preset は preset の候補（#359、#302） | 差分あり。潜在距離は、学習の仕様が決まるまで preset の候補のまま残す（#359） | [DYNAMIC_MACHINE_V1.md](tree/DYNAMIC_MACHINE_V1.md) の v1 の範囲と未実装の表（#359） |
| シーソー（#369） | 2手の集約（Expected・WorstCase・割引）、左右鏡映の評価器 | 集約の手法は、既存の preset に重なるものが無い。左右の対称性の評価器は、特定の公式 AI の固有の評価なので、preset にしない | 差分あり。集約は手法 preset の候補（#302）。評価器は公式 AI の内部に残す（#302、#369） | [SEESAW_V1.md](SEESAW_V1.md) の着手選択と成分（#369） |

### 重複の判定

- 監査済みの3件のうち、`alpha-beta` と `mcts-puct` の実装を公式個体が部品として参照しているものはありません（#358、#359、#369、#302）。
- 手法の部分が既存の preset と同じ方式であっても、公式個体の評価器や規則を含むものは、そのまま参照して重複させません（#302）。

### 判断（設計が未定の箇所）

| 箇所 | 決めたこと | 理由 | 退けた案 |
| --- | --- | --- | --- |
| 公式個体の部品化 | 監査済みの個体は、今の実装を変えず、preset を参照させません | #302 の完了条件に、公式個体の再構成は含まれていないため（#302） | 監査のたびに個体を preset の組み合わせへ作り替える案は、実装の作業になるため、この監査の範囲に入れません（#505） |
| 手法 preset の候補 | 閾値証明探索、2手の集約、潜在距離を候補として記録します | 名前付きの個体に依存しない一般の手法として定義できるため（#302） | 候補を公式個体の名前の下に置く案は、#302 の「名前付き AI の内部実装に依存しない」に反するため退けます（#302） |
| 評価器 | 左右対称性などの個体固有の評価器は、公式個体の中に残します | 特定の思想を核にする評価は、公式個体の固有の目的に当たるため（#369、#302） | 評価器も汎用の preset として登録する案は、公開の対象を広げる実装になるため、この監査では行いません（#302） |

### 未完了（#505、#302）

- #205 配下の名前付き公式個体の全数照合: #205、#505。
- 閾値証明探索、2手の集約の手法 preset の登録: #302、#505（手法ごとの Issue で追加します）。
- 監査した3件以外の公式個体の照合: #505。
