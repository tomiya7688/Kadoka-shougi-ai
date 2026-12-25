# Preset と公式 AI の契約（設計案）

- 目的: 一般的な AI 手法を Preset として誰でも選び、組み合わせ、学習し、保存できる契約を定めます。
- 状態: 一部実装済み（Issue #302）。manifest、checkpoint、Preset カタログ、公式 AI の分離、参考 Preset、custom AI の AI Pool 登録、CLI を実装済み。GUI と config ファイルからの利用は未実装です
- 最終確認日: 2026-12-25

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
- CLI は `preset_cli list`、`preset_cli show <id> [--heavy]`、`preset_cli compose <name> <id>...` です。内蔵カタログは次の 5 件です。
  - 学習を要しない手法（`learning: none`、対応ゲームは shogi、必要機能は `legal_moves`）: `alpha-beta`、`flat-monte-carlo`、`pure-tabu-search`、`pure-simulated-annealing`。軽量の既定値は既存実装の config 構造体の既定値から写しました。重い config は、既定値の根拠が無いため置いていません（`show <id> --heavy` は拒否されます）。
  - 学習を要する手法: `mcts-puct`（`learning: trainable`）。契約の確認用に残しています。重い config は学習器の設定が未決のため置いていません（#302）。学習器（#210、#211）に依存するため、他の学習を要する手法の登録は各手法の Issue で追加します（#302）。
  - 暫定値の扱い: `flat-monte-carlo` の trials などは暫定 preset（#475）の既定値、`pure-simulated-annealing` の calibration_samples は暫定値（#484）です。

## 未実装（#302）

- GUI の Preset 選択画面は未実装です。GUI の Issue が決まった後に追加します（#302）。
- 全手法の Preset 登録は、各手法の Issue で順に追加します（#302）。
- 学習を要する Preset の untrained 状態からの学習開始は、学習器（#210、#211）に依存するため未接続です（#302）。

## 仕様不足（#302）

次の値と形式は仕様が決まっていないため、推測で実装していません（#302）。

- 設定ファイル（config）から Preset を読み込む形式（JSON か、他の形式か）と、置き場所（パスの指定方法）。決まるまで CLI は組み込みカタログだけを使います（#302）。
- 学習を要しない手法の重い config（例: alpha-beta の深さ、flat-monte-carlo の試行数）の値。既定値の根拠が無いため、現在は重い config を置いていません（#302）。
- `mcts-puct` の重い config（playouts など）。学習器の設定（#210、#211）で決めます（#302）。
- GUI の Preset 選択画面の仕様（一覧の表示方法、組合せの操作）。GUI の Issue で決めます（#302）。
- 学習を要する Preset の学習開始（untrained から学習し、checkpoint を保存する流れ）の接続。学習器（#210、#211）が完了した後に決めます（#302）。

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
- [賢者メリースライムの構成と部品の評価](../specifications/SAGE_COMPOSITION_V1.md)
- [ユーザー登録 AI とユーザーのリーグ](../specifications/USER_REGISTERED_LEAGUE_V1.md)
- [賢者メリースライムの強さの目標](../specifications/SAGE_STRENGTH_TARGET.md)
