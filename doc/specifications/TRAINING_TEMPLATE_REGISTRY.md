# 学習テンプレートRegistry

- 目的: 学習方式（教師あり・Policy-Value・TD）を宣言的な学習テンプレートとして登録、参照、列挙するRegistryの仕様を示します。
- 状態: 実装済みの最小版です。メモリ内のコアと、JSONによる往復保存を含みます。学習処理本体は対象外です。
- 最終確認日: 2026-12-28

## 要約

学習テンプレートRegistryは、学習方式の宣言を `識別子 + 版番号` の組で保持します。テンプレートには、学習方式、ハイパーパラメータの範囲と既定値、必要なdatasetの役割、checkpointに必須の項目、ハードウェアの推奨と要件、互換情報を書きます。

Registryは次の性質を持ちます。

- 登録時に全項目を検証し、不正な値・未知の項目・重複を拒否します。
- 登録したテンプレートは変更できません。変更には新しい版番号での登録が必要です。
- 参照は登録済みの内容のコピーを返します。
- 永続化は `kadoka.training_template_registry` schema版1のJSONで行い、往復で同じ内容に戻ります。未知のschema名とschema版は構造化エラーで拒否します。
- コアはメモリ内だけで動き、ファイルシステムには触れません。

学習処理（損失・勾配の計算、ネットワーク、学習ループ）は含みません。テンプレートは「どの学習をどの条件で行うか」を宣言するだけです。

## 目的と非対象

| 区分  | 内容                                         |
| --- | ------------------------------------------ |
| 目的  | 学習方式の宣言を登録、検証、列挙、保存できる形で管理する               |
| 非対象 | 各高度trainerの本体、学習の実行、ファイル保存、checkpointの読み書き |

## 用語

| 用語                 | 意味                                                                                                                            |
| ------------------ | ----------------------------------------------------------------------------------------------------------------------------- |
| テンプレート             | 学習方式の宣言。版番号を持つ不変のエントリです                                                                                                       |
| 識別子（template_id）   | テンプレートを表す小文字の名前です。例: `supervised_policy`                                                                                      |
| 版（version）         | 1以上の整数です。同じ識別子の中で変更のたびに増やします                                                                                                  |
| 学習方式（trainer_type） | `supervised`・`policy_value`・`temporal_difference` のいずれかです                                                                     |
| 既定の設定              | 各ハイパーパラメータの既定値です。範囲の `default_value` として持ちます                                                                                  |
| 役割（dataset role）   | 学習に必要なdatasetの用途名です。`training`・`validation`・`benchmark`・`league_eval` のいずれかで、DatasetRoleの名前と一致させます。例: `training`、`validation` |

## テンプレートの構成

| 項目                           | 型      | 規則                                                                         |
| ---------------------------- | ------ | -------------------------------------------------------------------------- |
| `template_id`                | 文字列    | 小文字英字で始まり、英小文字・数字・`_`・`-` のみ。64文字以内                                        |
| `version`                    | 整数     | 1以上1000000以下                                                               |
| `display_name`               | 文字列    | 整形されたUTF-8。空白のみ・制御文字は不可。128バイト以内                                           |
| `trainer_type`               | 列挙     | 3種類のいずれか                                                                   |
| `hyperparameters`            | 配列     | 件数は64以下。各要素の規則は次の表                                                         |
| `required_dataset_roles`     | 文字列配列  | 1件以上16件以下。重複不可。DatasetRoleの名前（training・validation・benchmark・league_eval）のみ |
| `required_checkpoint_fields` | 文字列配列  | 1件以上64件以下。識別子形式で重複不可                                                       |
| `hardware`                   | オブジェクト | 次の表                                                                        |
| `compatibility`              | オブジェクト | 次の表                                                                        |

### ハイパーパラメータの規則

| 項目                                  | 規則                               |
| ----------------------------------- | -------------------------------- |
| `name`                              | 識別子形式。同じテンプレート内で重複不可             |
| `minimum`・`maximum`・`default_value` | 有限の数値のみ。`minimum` は `maximum` 以下 |
| `default_value`                     | `minimum` 以上 `maximum` 以下        |
| `integer`                           | `true` のとき、3つの値はすべて整数である必要があります  |

### ハードウェアと互換情報の規則

| 項目                                              | 規則                                        |
| ----------------------------------------------- | ----------------------------------------- |
| `gpu_required`                                  | `true` のとき `gpu_preferred` も `true` が必要です |
| `gpu_preferred`                                 | GPUの優先使用を示します                             |
| `min_memory_mb`                                 | 1048576以下。0は指定なしを表します                     |
| `preferred_precision`                           | `fp32`・`bf16`・`fp16` のいずれかです              |
| `architecture_id`                               | 識別子と同じ形式です（`-` を許します）                     |
| `min_checkpoint_schema`・`max_checkpoint_schema` | 1以上1000以下です。最小は最大以下が必要です                  |
| `input_feature_sets`                            | 1件以上32件以下。識別子形式で重複不可です                    |

## 検証と登録

検証は `validate_training_template` が全問題を配列で返します。登録は `register_template` が検証を行い、最初の問題を構造化例外として送出します。

登録の手順は次のとおりです。

1. テンプレート全体を検証します。問題があれば例外を送出し、registryは変更しません。
2. 同じ識別子と版の組が登録済みなら `DuplicateTemplateVersion` で拒否します。既存の内容は変わりません。
3. 問題がなければ、識別子ごとの版番号表へ追加します。

## 参照と列挙

| 操作                   | 結果                                |
| -------------------- | --------------------------------- |
| `find(id, version)`  | 登録済みテンプレートのコピー、または未登録なら `nullopt` |
| `latest_version(id)` | 最大の版番号、または未登録なら `nullopt`         |
| `list_versions(id)`  | 版番号の昇順一覧。未登録なら空                   |
| `list_templates()`   | 識別子の辞書順、同じ識別子では版の昇順に並んだ要約         |
| `size()`             | 版を区別した登録総数                        |

テンプレートを更新・削除する操作はありません。registryの内容は登録の追加だけで変わります。

## 永続化

永続化はJSONの1行で、次の形になります。

```json
{"schema":"kadoka.training_template_registry","schema_version":1,"templates":[...]}
```

- `schema` は `kadoka.training_template_registry` と完全一致する必要があります。違う場合は `UnsupportedSchemaName` を送出します。
- `schema_version` は1だけを受け付けます。それ以外は `UnsupportedSchemaVersion` を送出します。
- `templates` は登録と同じ規則で1件ずつ復元します。項目パスは `templates[i]` から始まります。
- 最上位と各テンプレートの未知の項目は拒否します（`UnknownField`）。
- JSONの重複キーは拒否します（`DuplicateEntry`）。入れ子は32段までです。
- 数値は最短の往復可能な表記で書きます。そのため復元後の再シリアライズは元の文字列と一致します。

## エラー種別

| 種別                         | 意味                  |
| -------------------------- | ------------------- |
| `InvalidField`             | 形式が不正、または必須項目がありません |
| `OutOfRange`               | 値が範囲外です             |
| `UnknownField`             | 許可されていない項目があります     |
| `DuplicateEntry`           | 同じ名前やキーが重複しています     |
| `DuplicateTemplateVersion` | 同じ識別子と版が登録済みです      |
| `NotFound`                 | 内部の整合性が崩れたときに使います   |
| `TypeMismatch`             | JSONの型が期待と違います      |
| `MalformedJson`            | JSONの構文が不正です        |
| `UnsupportedSchemaName`    | schema名が未知です        |
| `UnsupportedSchemaVersion` | schema版が未対応です       |

例外は `TrainingTemplateRegistryError` で、種別（`code()`）と項目パス（`field()`）を持ちます。

## 参照テンプレート

同梱の参照テンプレートは3件です。いずれも版1で、学習方式ごとの代表的な宣言です。

| 識別子                     | 学習方式                  | 役割                      | 特徴                                                                     |
| ----------------------- | --------------------- | ----------------------- | ---------------------------------------------------------------------- |
| `supervised_policy`     | `supervised`          | `training`、`validation` | 学習率・バッチ・エポック・重み減衰を持ちます                                                 |
| `policy_value_baseline` | `policy_value`        | `training`、`validation` | 価値損失の重みを持ち、リプレイ位置をcheckpointに含みます。自己対局データは生成元（source_type）で表し、役割にはしません |
| `td_value_baseline`     | `temporal_difference` | `training`、`benchmark`  | 割引率と減衰係数を持ち、GPUは任意です                                                   |

これらは宣言であり、学習結果の性能や収束を保証しません。

## 既定値と退けた案

参照テンプレートの既定値は、既存コードと文献から1つずつ選んだ値です。学習の実験は行っていないため、ここで選んだ値は「リーグ評価で調整を始める出発点」であり、最良値であることは示していません。最良値は後述の探索器が、リーグ評価の結果から決めます。根拠が推測の項目は「推測」と書きます。

### 学習方式ごとの既定値

| テンプレート | 項目 | 範囲 | 既定値 | 選定理由 | 根拠 | 退けた案 | 調整 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `supervised_policy` | 学習率 | 1e-5〜1e-1 | 1e-3 | 最適化手法の標準の既定値で、既存の学習コードも同じ値を使うため | `tools/learning_core/trainer.py` の `TrainConfig.lr`（AdamW）。Adam の既定値 1e-3 | 1e-2（発散しやすいと推測）、1e-4（同じ学習時間では遅いと推測） | #66 |
| `supervised_policy` | バッチ | 16〜4096 | 256 | 既存の学習コードの既定値と揃えるため | `tools/learning_core/trainer.py` の `TrainConfig.batch_size` | 512（前の宣言値。既存コードと揃えるため退けた）、32・64（既存に根拠が無い） | #66 |
| `supervised_policy` | エポック | 1〜100 | 10（#66） | 推測。既存に教師あり学習の既定値が無い | 推測を含む。`tools/population` の 30 は #325 の別課題の値のため根拠にしない | 30（別課題の値）、1（収束しない懸念。推測） | #66 |
| `supervised_policy` | 重み減衰 | 0〜1e-2 | 1e-4 | 既存の学習コードの既定値と揃えるため | `tools/learning_core/trainer.py` の `TrainConfig.weight_decay` | 1e-2（範囲の上限。既存コードと離れる） | #66 |
| `policy_value_baseline` | 学習率 | 1e-5〜1e-1 | 1e-3 | `supervised_policy` と同じ理由 | 同上 | 同上 | #66 |
| `policy_value_baseline` | バッチ | 16〜4096 | 256 | 既存の学習コードの既定値と揃えるため | `tools/learning_core/trainer.py` の `TrainConfig.batch_size` | 512（既存コードと揃えないため退けた） | #66 |
| `policy_value_baseline` | 価値損失の重み | 0〜10 | 1.0 | 方策損失と価値損失を同じ重みで足す既存の損失に合わせるため | `tools/learning_core/trainer.py` の損失（方策損失 + value_weight × 価値損失）と `TrainConfig.value_weight` の既定値 1.0 | 0.5・2.0（既存の根拠が無い）、0（価値を学ばない） | #66 |
| `td_value_baseline` | 割引率 | 0.5〜1.0 | 0.99（#66） | 1に近い値で、盤上の結果（勝敗）を遠い手まで伝えるため。推測を含む | 推測を含む。TD 学習で一般的に使われる値 | 0.9（`tools/specialty/include/kadoka/specialty/seesaw_policy.hpp` の 2 手先の割引。別の目的のため根拠にしない）、0.5（`tools/blame` の手を遡る減衰。別の目的） | #66 |
| `td_value_baseline` | 減衰係数（trace decay） | 0〜1 | 0.8（#66） | 推測。TD(λ) で一般的な 0.8 付近の値を選ぶ | 推測を含む。1.0 は TD(1) に当たり分散が大きく、0 は 1 歩の TD(0) に当たる | 1.0（分散が大きい）、0（1 歩の TD）、0.7・0.9（根拠が無い） | #66 |
| `td_value_baseline` | 学習率 | 1e-5〜1e-1 | 1e-3 | `supervised_policy` と同じ理由 | 同上 | 同上 | #66 |

### 必要メモリの既定値

| テンプレート | 既定値（MB） | 選定理由 | 根拠 | 退けた案 | 調整 |
| --- | --- | --- | --- | --- | --- |
| `supervised_policy` | 4096 | 対象 GPU（GTX1080 級、VRAM 8 GB）の半分を上限にし、他の処理の余裕を残すため。推測を含む | 対象環境の記述（`doc/ai_catalog/ISSUES_356-302.md` の GTX1080 Standard）。使用量は測っていない | 8192（全量。余裕が無い）、2048（教師あり学習で足りるかを確かめていない） | #66 |
| `policy_value_baseline` | 6144 | 残りの方策・価値の共有ネットワークは `supervised_policy` より大きいため、対象 GPU の 75% を上限にする。推測を含む | 同上。使用量は測っていない | 8192（全量。他の処理の余裕が無い）、4096（大きいネットワークに足りない懸念。推測） | #66 |
| `td_value_baseline` | 2048 | 互換情報の `value_mlp_v1`（小さい全結合の値モデル）に合わせ、対象 GPU の 25% を上限にする。推測を含む | `compatibility.architecture_id` の `value_mlp_v1` | 4096（小さいモデルに不要）、1024（根拠が無い） | #66 |

- 推測を含む項目は、学習曲線と実機の使用量で確かめるまでの既定値として扱います。確かめた結果で値を変える時は、新しい版で登録します。
- 必要メモリは学習の実行時に測って確かめます（#66）。

## 既定値の探索（リーグ評価による調整）

既定値は、テンプレートの探索範囲の中からリーグの評価値（勝率など）で選び直せるようにします。探索器は `search_template_hyperparameters` です。

| 項目 | 仕様 |
| --- | --- |
| 入力 | テンプレート、`TemplateSearchConfig`（乱数種 `seed`、評価回数 `trials`。1〜1000）、評価関数 `TemplateScoreFunction` |
| 評価関数 | パラメータ名から値への対応を受け取り、評価値（大きいほど良い）を返す。有限値でなければ探索は失敗する |
| 候補 | 1件目は既定値。2件目以降は乱数で範囲内の値を作る |
| 乱数 | `std::mt19937_64` のみを使い、一様な実数は出力から自前で作る。標準の分布の実装差に依らず、同じ種なら同じ候補列になる |
| 対数の一様分布 | 最小値が正で、最大値が最小値の100倍以上の範囲（学習率・バッチ・エポック）は対数の空間で一様に選ぶ。桁ごとに同じ確率で候補が出る |
| 整数 | 整数の項目は四捨五入し、範囲内に丸める |
| 結果 | 全候補の値と評価値の記録、最良の候補の位置。同点なら先に評価した候補（既定値を優先する） |
| 保証 | 既定値を評価するため、最良の評価値は既定値の評価値以上になる |

退けた案は次のとおりです。

- グリッド探索: 項目が増えると候補数が指数的に増えるため退けました。
- ベイズ最適化: 少ない評価で良い候補を探せますが、代理モデルの依存を増やすため、この段階では退けました。
- 学習結果による逐次の絞り込み: 学習基盤（#66）と評価関数が揃ってから検討します。

### 未実装（依存項目）

- 評価関数の本体のうち、1局を指す処理（`LeagueMatchPlayer` の実体）は未実装です。依存先は対局評価（#428 のリーグ対戦からの学習）です。探索器は評価関数を受け取るだけで、対局の仕組みを持ちません。
- リーグの対局カードから候補の得点率を求める接続は実装済みです（後述の「リーグ評価への接続」）。試験では、学習率が3e-3の時に候補が全勝する人工の対局関数を使います（#428）。
- 学習の実行、学習曲線による既定値の確認、実機のメモリ使用量の測定は、学習基盤（#66）が揃うまで行いません。

## リーグ評価への接続

探索器の評価関数は、リーグの対局から候補の得点率を求めて作ります。`make_league_score_function` が `TemplateScoreFunction` を返します（Issue #66）。

| 項目 | 仕様 |
| --- | --- |
| 入力 | `ParticipantRegistry`（候補と対戦相手）、`LeagueEvaluationConfig`（候補のID、対局カードの方式と乱数種）、`LeagueMatchPlayer`（1局を指す処理） |
| 対局カード | `league::create_schedule` で作り、候補が参加する対局だけを残す。対局数は候補の相手ごとに2局（先後入替え） |
| 得点 | 候補側の勝ち1、引き分け0.5、負け0。得点の合計を対局数で割った得点率（0以上1以下）を評価値にする |
| 対局の実行 | `LeagueMatchPlayer` が先手視点の `GameResult` を返す。実体は利用者が与える（対局評価 #428） |
| 候補の値 | 探索器が渡すハイパーパラメータを `LeagueMatchPlayer` へそのまま渡す。学習の実行は学習基盤（#66）の仕事 |
| 既定値 | `scheduler` は `league::SchedulerOptions` と同じ（round_robin、seed 0）。得点率は対局の順序に依らないため、既定値のまま使う。理由と退けた案: 同じ入力から同じ対局順になり再現しやすい。乱数の方式を変えても候補の得点率は変わらない（#66） |

退けた案は次のとおりです。

- 全ての個体同士の対局を指す: 候補の得点率に影響しない対局まで指すため、対局の計算量を無駄にします。退けました（#428）。
- Glicko の rating を評価値にする: rating は対局の順序に依るため、同じ対局結果でも順序で値が変わります。得点率を使い、rating は別に記録します（#428）。

## テンプレートの選択画面と学習率の自動推定

| 項目 | 仕様 |
| --- | --- |
| 画面 | `ui/training_template/`。`tools/ui_server/serve.py` で配信します。テンプレートを選び、範囲内の値を入れて、選択 JSON（`kadoka.training_selection` 版1）を作ります。学習は実行しません |
| 一覧 | `templates.json` は参照テンプレートの直列化と同じ内容です。`training_template_registry_test` が一致を検査します |
| 選択の検査 | `python3 -m tools.learning_core.template_selection 選択.json`。未登録・範囲外・未知の項目・整数でない値は終了コード 2 で拒否します。`supervised`・`policy_value` は `TrainConfig` の引数も出力します |
| TD | 選択と検査はできますが、学習器の設定にはできません（共通 Trainer I/F: #43・#211） |
| 学習率 `auto` | `--data`（x・pi・v の npz）・`--in-shape`・`--policy-dim` を指定します。最大 4096 行で短い学習（2 エポック、検証 25%）を行い、[1e-5, 1e-1] を格子と黄金分割で探して、検証損失が最小の値を選びます |
| 既定値の測定 | `python3 -m tools.learning_core.template_probe <項目>` で、合成データの候補ごとの検証損失を測ります。合成データの結果は実データの最良値を保証しないため、登録の既定値は変えていません（#66） |
| 試験 | CTest `training_template_selection_test` |

## 学習ジョブの実行器（run_heavy_slot）

学習ジョブを同時に1件だけ、1コアに固定して実行し、学習率の探索結果を残す実行器です。入口は `tools/heavy_job/run_heavy_slot.sh <job.json>` で、本体は `tools/heavy_job/heavy_slot.py` です。

### job.json

```json
{"command": ["python3", "train.py", "--lr", "{lr}", "--seed", "{seed}"], "results_dir": "out/run1", "seed": 7}
```

- command の引数の `{lr}` は学習率、`{seed}` は seed に置き換えます。`{lr}` が無い command は設定不備（終了コード 2）です。
- 環境変数 `KADOKA_LEARNING_RATE` と `KADOKA_SEED` も子プロセスへ渡します。
- 学習コマンドは、標準出力の最終行に `{"val_loss": 数値}` の JSON を出す必要があります。読めない時は失敗（終了コード 3）です。

### 同時実行と1コア固定

- flock のロックファイルを非待機で取ります。既定の場所は `${TMPDIR:-/tmp}/kadoka_heavy_slot.lock` で、`KADOKA_HEAVY_SLOT_LOCK` で変更できます。
- 取れない時は何も実行せず、終了コード 75 で終わります。`result.json` は書きません。
- 学習コマンドは `taskset -c 0` で core 0 に固定します。

### 学習率の探索

- 学習率の既定値は持ちません。
- 対数スケールの範囲 [1e-5, 1e-1]（log10 で -5 から -1）を、等間隔の 9 点（0.5 刻み）で測ります。
- 検証損失が最小の点の両隣を区間にし、黄金分割で 12 回縮めます。
- 試行は合計 23 回です（格子 9 + 黄金分割の初期 2 + 反復 12）。同じ値の時は先に実行した点を選びます。
- 試行が1件でも非0で終了した時点で探索を打ち切ります。

### result.json

| キー                  | 内容                                                                   |
| ------------------- | -------------------------------------------------------------------- |
| exit_code           | 0 は成功。失敗時は失敗した試行の終了コード                                               |
| started_utc / finished_utc | 開始と終了の時刻（UTC、ISO 8601）                                                |
| stdout_tail         | 成功時は選んだ試行、失敗時は失敗した試行の標準出力の末尾 200 行                                   |
| command             | job.json の command（テンプレートのまま）                                        |
| seed                | job.json の seed                                                      |
| learning_rate       | 選んだ学習率（失敗時は null）                                                    |
| validation_loss     | 選んだ検証損失（失敗時は null）                                                   |
| search_history      | 試行の列。各要素は log10_lr、learning_rate、exit_code、validation_loss を持つ          |
| error               | 失敗の理由（成功時は null）                                                     |

### 終了コード

| 値      | 意味                                                                 |
| ------ | ------------------------------------------------------------------ |
| 0      | 成功                                                                 |
| 2      | 設定不備（job.json が不正、`{lr}` が無い、result.json を書けない、引数が不正）                |
| 3      | 学習出力の最終行が読めない                                                      |
| 75     | ロックを取れない（別の学習ジョブが実行中）。何も実行せず、result.json も書かない                    |
| 127    | 学習コマンドを起動できない                                                      |
| その他  | 学習コマンドの終了コード（シグナルで終わった時は 128 + シグナル番号）                              |

### 試験

- `tests/heavy_slot_test.py` を CTest の `heavy_slot_test` として登録します。成功・失敗・ロック競合の 3 件を、`python3 -c` の数行の合成データで検査します。大きな学習は実行しません。

### 非対象

- 学習の中身（モデル、損失、データ）は対象外です。学習コマンドが検証損失を出すことだけを前提にします。
- 複数ジョブの並列実行は対象外です（1件ずつ実行します）。

## 関連ファイル

| 種類      | パス                                                                             |
| ------- | ------------------------------------------------------------------------------ |
| ヘッダー    | `tools/training_recipe/include/kadoka/training/training_template_registry.hpp` |
| 実装      | `tools/training_recipe/src/training_template_registry.cpp`（登録簿と参照テンプレート）       |
| 実装      | `tools/training_recipe/src/training_template_validation.cpp`（検証）               |
| 実装      | `tools/training_recipe/src/training_template_json.cpp`（JSON の解析と直列化）           |
| 内部ヘッダー  | `tools/training_recipe/src/training_template_internal.hpp`（翻訳単位間の共有）           |
| テスト     | `tests/training_template_registry_test.cpp`                                    |
| 実装      | `tools/training_recipe/src/training_template_search.cpp`（既定値の探索器）                       |
| ヘッダー    | `tools/training_recipe/include/kadoka/training/training_template_search.hpp`（探索器）         |
| テスト     | `tests/training_template_search_test.cpp`（探索器の範囲・再現性・最良値・不正入力）                  |
| 実装      | `tools/training_recipe/src/training_league_evaluator.cpp`（リーグ評価の評価関数）                  |
| ヘッダー    | `tools/training_recipe/include/kadoka/training/training_league_evaluator.hpp`（リーグ評価の評価関数） |
| テスト     | `tests/training_league_evaluator_test.cpp`（得点率・候補の対局のみ・先後・値の受け渡し・不正入力）       |
| 既存の類似仕様 | `tools/training_recipe`（学習recipeの検証と正規化）                                       |
| 実行器    | `tools/heavy_job/run_heavy_slot.sh`（ロックと入口）                                    |
| 実行器    | `tools/heavy_job/heavy_slot.py`（学習率の探索と result.json）                          |
| 試験      | `tests/heavy_slot_test.py`（CTest `heavy_slot_test`）                                |
| 画面      | `ui/training_template/`（テンプレートの選択画面と一覧） |
| 学習側     | `tools/learning_core/template_selection.py`・`lr_estimator.py`・`template_probe.py` |
| 試験      | `tests/training_template_selection_test.py`（CTest `training_template_selection_test`） |

既存の学習recipeは `architecture_id` と有効設定JSONを扱います。本Registryのテンプレートは、その前段として「どの学習方式を、どの範囲で行えるか」を宣言します。

## 検証

- テストは正常系・異常系・往復・版管理・JSONの異常・参照テンプレートの設計書との一致を確認します。
- 探索器のテストは、候補の範囲・既定値の1件目・対数の分布・同じ種での再現・最良値・不正入力の拒否を確認します。
- リーグ評価の試験は、得点率（全勝・全敗・引き分け・先後で分かれる）、候補が参加する対局だけが指されること、先後が同数であること、値の受け渡しと再現性、不正入力の拒否を確認します。
- CMakeのBUILD_TESTING時に `training_template_registry_test` として登録されています。本仕様は実装の規則を定めます。

## 仕様不足（#66）

次の項目は、設計書内に根拠を示せないため、仮の値として扱います。値を確定するには、学習基盤（#66）の学習曲線と実機の測定が必要です。確定まで、登録の値は変えずに「推測」として記録します。

| テンプレート | 項目 | 現在の既定値 | 根拠の不足 | 確定に必要な情報 |
| --- | --- | --- | --- | --- |
| `supervised_policy` | エポック | 10（#66） | 既存の教師あり学習に既定のエポック数が無い | 学習曲線（収束するエポック数） |
| `supervised_policy` | 必要メモリ | 4096 MB（#66） | 対象GPUの半分という上限の取り方が推測。使用量を測っていない | 実機のピーク使用量 |
| `policy_value_baseline` | 必要メモリ | 6144 MB（#66） | 共有ネットワークの大きさを測っていない | 実機のピーク使用量 |
| `td_value_baseline` | 割引率 | 0.99（#66） | TD学習の一般的な値という推測。盤上の結果を遠い手へ伝える効果を確かめていない | 学習曲線（割引率ごとの評価） |
| `td_value_baseline` | 減衰係数 | 0.8（#66） | TD(λ)の一般的な値という推測 | 学習曲線（減衰係数ごとの評価） |
| `td_value_baseline` | 必要メモリ | 2048 MB（#66） | `value_mlp_v1` の大きさはリポジトリに定義が無く、根拠にできない | `value_mlp_v1` の実際のパラメータ数と実機のピーク使用量 |

- 上の項目は、リーグ評価による探索（`search_template_hyperparameters`）の範囲に含めて調整できます。確定した値は新しい版で登録します。
- 学習の実行と実機の測定は、学習基盤（#66）の作業として行います。本設計書の時点では行っていません。

## 未解決事項

- CMakeLists.txt へのライブラリとテストの登録は済んでいます。
- テンプレートから実際の学習器を生成する仕組みは対象外です。
- 1局を指す処理（`LeagueMatchPlayer` の実体）は対局評価（#428）で作ります。既定値の調整は、その実体と学習基盤（#66）が揃った後に行います。学習曲線・実機メモリによる確認も学習基盤（#66）が揃うまで未実施です。既定値の理由は「既定値と退けた案」を参照してください。
