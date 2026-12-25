# Model Soup（重み平均）v1

- 目的: 同じ初期モデルから学習した複数 checkpoint の重みを平均し、追加の推論コストなしで強さを確かめる
- 状態: 一部実装（v1）。重みの平均・Hall of Fame の除外・greedy 採否・多様性低下量の判定を実装済み。calibration・league strength の評価と checkpoint 読み込みは未実装（依存または仕様不足: 後述）
- 最終確認日: 2026-12-23
- 関連文書: [学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)、[Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md)、[リーグ多様性メトリクス](../specifications/LEAGUE_DIVERSITY_METRICS.md)

## 要約

本書は、同一の pretrained model から fine-tune した複数 checkpoint の重みを統合する `kadoka::training` の関数を定義します。統合方式は uniform soup と greedy soup の2つです（Wortsman et al., ICML 2022, arXiv:2203.05482）。入力は候補の重みと設定の識別子だけで、評価値は呼び出し側が関数として渡します。Hall of Fame 個体は平均に入れず、結果へ別に残します。

## 目的と背景

異なる seed・data mix・opponent mix で学習した checkpoint を平均すると、個々の弱点が相殺されて強さが上がる場合があります。一方で、平均は個体の特徴を薄めます。リーグで強い個体が失われると、以後の対局データの多様性も下がります。そのため本機能は、統合の可否を評価値で決め、統合元と統合後の距離を記録して個性の消失を確認できるようにします。

## 入力

入力は `SoupCandidate` の配列です。

| フィールド        | 型                 | 意味                                                  |
| ------------ | ----------------- | --------------------------------------------------- |
| `id`         | `string`          | checkpoint の ID。空と重複は拒否します                           |
| `config_hash` | `string`          | 学習設定の識別子。全候補で一致している必要があります。空は拒否します                  |
| `provenance` | `string`          | seed・data mix・opponent mix の記述。統合の判断には使いません             |
| `hall_of_fame` | `bool`          | 真の候補は平均に入れず、結果の `preserved_hall_of_fame_ids` に残します |
| `weights`    | `vector<double>`  | 重み。全候補で要素数が一致し、全要素が有限値である必要があります                   |

## 統合方式

### uniform soup

`uniform_soup` は通常候補（Hall of Fame 以外）の重みを要素ごとに算術平均します。候補は ID 順に並べて加算するため、入力の順序に依らず同じ結果になります。

### greedy soup

`greedy_soup` は次の手順で統合集合を作ります。

1. 通常候補を評価関数で1件ずつ評価し、評価値の高い順（同点は ID 順）に並べます。
2. 最良の候補を統合集合の初期値にします。
3. 次の候補を加えた平均を評価し、評価値が現在の統合より**大きい時だけ**統合集合に残します。同点の候補は加えません。
4. 最終的な統合集合の平均と評価値を返します。

同点で加えない理由は、評価上の利益がない変更で個性を薄めないためです。

## 多様性低下量の判定

`judge_diversity_loss` は、統合前後の正規化エントロピーを比べ、多様性の低下が許容値以内かを判定する純粋関数です。正規化エントロピーは [リーグ多様性メトリクス](../specifications/LEAGUE_DIVERSITY_METRICS.md) の結果から取ります。

- 低下量は「統合前の値 − 統合後の値」です。負なら多様性は増えています。
- 低下量が許容値以下なら採用、超えたら不採用です。許容値ちょうどは採用します。
- 許容値は引数で必ず与えます。既定値は定めていません。仕様不足のため、値は #251 で別途決めます。
- 入力は 0 以上 1 以下の有限値だけを受け付けます。範囲外は `invalid_argument` で拒否します。

## Hall of Fame の扱い

`hall_of_fame` が真の候補は、平均の対象から必ず外れます。結果の `preserved_hall_of_fame_ids` に ID 順で残すため、呼び出し側はその個体を統合前の重みのまま保存できます。Hall of Fame だけを与えた入力は、統合元がないため拒否します。

## 出力

出力は `SoupResult` です。

| フィールド                         | 意味                                                    |
| ----------------------------- | ----------------------------------------------------- |
| `weights`                     | 統合後の重み                                               |
| `ingredient_ids`              | 統合に使った候補の ID（ID 順）                                    |
| `preserved_hall_of_fame_ids`  | 平均から除外して残す Hall of Fame 個体の ID（ID 順）                 |
| `distance_to_soup`            | 各統合元と統合後の重みの L2 距離（`ingredient_ids` と同じ順序）              |
| `soup_score`                  | greedy soup の最終評価値。uniform soup では空                       |
| `evaluation_count`            | 評価関数の呼び出し回数。uniform soup では 0                         |

`distance_to_soup` は個性の消失を見る診断値です。良し悪しの判定は含みません。

## エラー

| 条件                                                 | 扱い                 |
| -------------------------------------------------- | ------------------ |
| 候補が空、ID が空または重複、`config_hash` が空または不一致               | `invalid_argument` |
| 要素数が不一致、要素数が 0、値が有限でない                            | `invalid_argument` |
| 通常候補が 0 件（Hall of Fame だけの入力を含む）                    | `invalid_argument` |
| 評価関数が有限でない値を返した                                    | `runtime_error`    |

## 未実装（依存）

本書の範囲外で、次の依存先が必要です。

- policy / value calibration の評価: 評価器（検証データ上の校正誤差）が必要です。評価関数は `greedy_soup` の引数として与えます。
- league strength の評価: リーグ対局の結果を評価値へ変換する仕組みが必要です。
- strategic diversity loss の確認: 多様性低下量の判定（`judge_diversity_loss`）は実装済みです。統合前後の正規化エントロピーを呼び出し側が取得する接続と、対局内容の比較は未実装です。対局内容の指標は本書の範囲外です。
- checkpoint の読み込みと保存、Hall of Fame 個体の永続保存: [Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md) の store と接続する必要があります。現在の実装は重みをメモリ上で受け取ります。

## 検証

検証は `tests/model_soup_test.cpp` で行います。確認する項目は次のとおりです。

- 算術平均と、入力順序に依らない結果
- Hall of Fame の平均からの除外と、結果への保存
- greedy soup で評価が上がる候補だけを残すこと、同点の候補を加えないこと
- 多様性低下量の判定（低下量の計算、許容値ちょうどの採用、許容値超えの不採用、範囲外の拒否）
- 不正入力（空、ID 重複、設定の不一致、要素数の不一致、非有限値、Hall of Fame だけ、評価値の非有限）の拒否

## 仕様不足（#251）

- policy / value calibration の評価指標: 誤差の定義（ECE など）、ビン数、検証データの取り方が本文にありません。推測で定めず、評価関数の側に委ねます。
- league strength の評価指標: リーグ対局の結果を評価値へ変換する規則が本文にありません。推測で定めず、評価関数の側に委ねます。
- 多様性低下の許容値: 既定値が本文にありません。呼び出し側の引数（`max_allowed_drop`）として扱います。
- Hall of Fame 個体の永続保存先と形式: 保存の仕様が本文にありません。現在は `preserved_hall_of_fame_ids` で ID を返すだけで、保存は行いません。

## 非対象

- 学習そのものと、学習後の再学習（Trainer の責務）
- 対局内容に基づく指標（move agreement・top-k overlap など）
- Auto Tuning への反映
