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

同梱の参照テンプレートは3件です。いずれも版2（版1から既定値を測定値へ改めた版）で、学習方式ごとの代表的な宣言です。

| 識別子                     | 学習方式                  | 役割                      | 特徴                                                                     |
| ----------------------- | --------------------- | ----------------------- | ---------------------------------------------------------------------- |
| `supervised_policy`     | `supervised`          | `training`、`validation` | 学習率・バッチ・エポック・重み減衰を持ちます                                                 |
| `policy_value_baseline` | `policy_value`        | `training`、`validation` | 価値損失の重みを持ち、リプレイ位置をcheckpointに含みます。自己対局データは生成元（source_type）で表し、役割にはしません |
| `td_value_baseline`     | `temporal_difference` | `training`、`benchmark`  | 割引率と減衰係数を持ち、GPUは任意です                                                   |

これらは宣言であり、学習結果の性能や収束を保証しません。

## 既定値と退けた案

版2の既定値は、下の「既定値の測定」の結果で決めました。合成データ上の値であり、実際の将棋データでの最良値は保証しません。実データでは学習率 `auto` と探索器で選び直します。版1の値は版2の登録で置き換えました（同じ版番号の値は変えません）。

| テンプレート | 項目 | 範囲 | 版2の既定値（版1） | 根拠 |
| --- | --- | --- | --- | --- |
| `supervised_policy` | 学習率 | 1e-5〜1e-1 | 1e-2（1e-3） | 格子の最小損失 2.795（1e-3 は 3.018、3e-3 は 2.909、3e-2 は 3.060） |
| `supervised_policy` | バッチ | 16〜4096 | 256（256） | 下の「バッチ」を参照 |
| `supervised_policy` | エポック | 1〜100 | 4（10） | 学習率 1e-2 の検証損失が最小のエポック |
| `supervised_policy` | 重み減衰 | 0〜1e-2 | 1e-4（1e-4） | 0〜1e-2 の差は 0.004 未満で、測定の差は無いと扱います |
| `policy_value_baseline` | 学習率 | 1e-5〜1e-1 | 1e-2（1e-3） | 格子の最小損失 2.755 |
| `policy_value_baseline` | バッチ | 16〜4096 | 256（256） | 下の「バッチ」を参照 |
| `policy_value_baseline` | 価値損失の重み | 0〜10 | 5.0（1.0） | 0・0.5・1・2・5 の中で最小（2.696） |
| `td_value_baseline` | 学習率 | 1e-5〜1e-1 | 3e-3（1e-3） | 二乗誤差 0.022（1e-3 は 0.142、1e-2 は 0.030） |
| `td_value_baseline` | 割引率 | 0.5〜1.0 | 0.99（0.99） | 0.9・0.95・0.99・1.0 の中で最小 |
| `td_value_baseline` | 減衰係数 | 0〜1 | 0.9（0.8） | 0.99 の下で 0.01239（0.8 は 0.01256）。差は小さく、seed 3 個の誤差の範囲です |

- エポックはデータ量に強く依存します。4 は 1,152 行の訓練データでの値です。実データでは検証損失による早期打ち切りを使います。

## 既定値の測定

`python3 -m tools.learning_core.template_probe <項目>` で再現します（`taskset -c 0`、1 スレッド、CPU、seed 0〜2 の平均）。盤面の項目は、5x5 の面 4 枚の合成データ 1,536 行（検証 25%）と、幅 16・深さ 2 の resnet を使います。検証指標は方策の交差エントロピーと価値の二乗誤差の和で、15 エポック（エポックの測定は 30）の最小値を比べます。

| 項目 | 結果（検証損失） |
| --- | --- |
| lr（supervised） | 3e-4: 3.346、1e-3: 3.018、3e-3: 2.909、1e-2: 2.795、3e-2: 3.060 |
| lr（policy_value） | 3e-4: 3.242、1e-3: 2.879、3e-3: 2.793、1e-2: 2.755、3e-2: 2.872 |
| バッチ（学習率 3e-3） | 16: 2.551、64: 2.761、256: 2.793、1024: 2.837 |
| 重み減衰 | 0: 2.792、1e-5: 2.793、1e-4: 2.793、1e-3: 2.790、1e-2: 2.789 |
| 価値損失の重み | 0: 2.909、0.5: 2.818、1: 2.793、2: 2.719、5: 2.696 |
| 組み合わせ（combined） | policy_value の版1の値 2.879、版2の値 2.644。supervised の版2は 4 エポックで 2.795 |
| 自動推定（seed 0、3 エポック） | supervised 0.0226、policy_value 0.0186 |

- バッチ: 同じエポック数では 16 が最小ですが、更新回数が 256 の約 16 倍になります。同じ計算時間の比較ではないため、256 のままにしました。
- TD（td）は、19 状態の左右移動の対局を 200 局学習し、真の価値との二乗誤差を測ります。学習率の比較は割引率 1.0・減衰係数 0.8 で行いました。
- 価値損失の重みの上限 10 は測っていません。
- 短い学習では大きい学習率が有利になるため、自動推定は格子の最小値より大きい値になる傾向があります。

### 必要メモリ（未確定）

GPU が無い環境のため、必要メモリは測れませんでした。参考として、`learning_core` の resnet（幅 64・深さ 4、入力 44x9x9、方策 2187、バッチ 256）の CPU 実行は、ピーク RSS が 306 MB から 488 MB へ増えました（パラメータ 1,762,416 個）。テンプレートの `architecture_id` の実体は未定義のため、この値で置き換えず、次の仮の値を残します。

| テンプレート | 仮の値（MB） |
| --- | --- |
| `supervised_policy` | 4096（#66） |
| `policy_value_baseline` | 6144（#66） |
| `td_value_baseline` | 2048（#66） |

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
- テンプレートの architecture を使う学習の実行は、共通 Trainer I/F（#43・#211）が揃うまで行いません。実機の GPU メモリ使用量は測っていません（#66）。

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
| 既定値の測定 | 「既定値の測定」を参照してください |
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

- 必要メモリ（3 テンプレート）は仮の値です（#66）。実機の GPU と、`architecture_id` の実体（#43・#211）が必要です。
- 版2の学習の既定値は合成データでの測定です。実データとリーグ評価での確認は、対局評価（#428）と共通 Trainer（#43・#211）の後に行います（#66）。

## 未解決事項

- CMakeLists.txt へのライブラリとテストの登録は済んでいます。
- テンプレートから実際の学習器を生成する仕組みは対象外です。
- 1局を指す処理（`LeagueMatchPlayer` の実体）は対局評価（#428）で作ります。
