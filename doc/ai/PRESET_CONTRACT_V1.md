# Preset と公式 AI の契約（設計案）

- 目的: 一般的な AI 手法を Preset として誰でも選び、組み合わせ、学習し、保存できる契約を定めます。
- 状態: 設計案（Issue #302 の方針に基づく。実装は未着手）
- 最終確認日: 2026-12-15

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

## Preset レジストリ（実装済み）

- `PresetRegistry`（`tools/preset_checkpoint/include/kadoka/preset_checkpoint/preset_registry.hpp`）が、検査済みの manifest と config の hash を ID で登録します。
- 登録時に `validate_preset_manifest` で検査し、同じ ID の二重登録と空の config hash を拒否します。
- `ids_for_game` で対応ゲームから Preset を探せます。`serialize` は ID 順の行形式（`kadoka.preset_registry.v1`）で書きます。
- `open_store` は登録済みの Preset の checkpoint store を、origin の規則（利用者は `users/`、公式 AI は `official/`）で開きます。利用者の Preset が公式の名前空間を指定すると、既存の `PresetCheckpointStore` が拒否します。
- テストは `tests/namida_golem_integration_test.cpp` です（`cfr-generic` を登録し、重複・不正・名前空間違反を確かめます）。
- 未実装: アプリ（GUI・CLI・config）からの Preset の選択、レジストリの永続化（読み込み）。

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
