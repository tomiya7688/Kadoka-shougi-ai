# かたいやつ用 学習 BadMoveEvaluator 仕様（v1）

- 目的: 公式AI「かたいやつ」の学習型 BadMoveEvaluator について、教師レコード・欠損の扱い・対局単位の分割・評価指標・false negative の収集・checkpoint metadata・学習済み予測器の接続を定めます。
- 状態: 一部実装済み（テスト付き、CMake に登録済み）。モデル本体と学習の実行は未実装（依存: 学習基盤の trainer と checkpoint store）。
- 最終確認日: 2026-12-23
- 親ページ: [悪手ラベル生成器 v1](../../training/BAD_MOVE_LABEL_GENERATOR_V1.md)
- 関連 Issue: #198（学習 BadMoveEvaluator と悪手教師データ生成）

> **この文書は日本語正本（canonical document）です。**

## 要約

学習型 BadMoveEvaluator は、「負けた側の手 = 悪手」にはせず、後続の再評価と咎められ方を教師にします。教師レコードには観測されたヘッドだけを記録し、未観測のヘッドを負例（0）として損失に入れません。学習と検証は局面単位ではなく対局単位で分け、評価は training loss だけで採用しません。false negative（安全と判定したのに後続評価で危険・崩壊した手）は高優先度の再学習候補にします。実装は `tools/bad_move_learning/`（CMake: `kadoka_bad_move_learning`）にあります。

## 教師レコード

`TeacherRecord` は1手につき1件です。一意キーは `game_id#ply#move` です。

| フィールド | 意味 |
| --- | --- |
| `game_id` / `ply` / `move` | 対局・手数・着手。`#` を含めません |
| `source` | 生成元（league / selfplay / external など） |
| `version` | 教師生成パイプラインの版 |
| `horizon` | 後続評価までの手数（1以上） |
| `observed_mask` | 観測されたヘッド。badness は必須で、risk と collapse は任意 |
| `target` | 観測済みヘッドの教師値（[0, 1]） |
| `confidence` | 後続評価の信頼度（[0, 1]）。高信頼の後続評価を選ぶ基準に使う |

v1 の学習ターゲットは badness（必須）、risk と collapse（任意の head）、confidence（校正の対象）です。どの head を使うかは `BadMoveCheckpointMetadata.enabled_heads` で記録します。

## 損失（欠損を負例にしない）

`masked_head_loss` は、各ヘッドで観測済みの組だけを平均二乗誤差に入れます。未観測の risk や collapse に予測値があっても損失に入りません。観測が0件のヘッドは `nullopt` で報告し、0 として扱いません。

## 対局単位の分割

`assign_game_splits` は、既存の `kadoka::dataset::split_by_game`（`tools/dataset_split`）で、同じ対局の手を同じ分割（学習・検証・テスト）に入れます。同じ seed なら同じ結果になります。比率は呼び出し側が `SplitRatios` で指定します。固定の混合比は決めず、公式 Auto Tuning の対象にします。

## 評価指標

`evaluate_learning_metrics` は、1つの分割（学習・検証・held-out・unseen-position など）ごとに次を求めます。値が求まらないものは `nullopt` です。

| 指標 | 定義 |
| --- | --- |
| `badness_ranking_accuracy` | 同一局面（game_id と ply が同じ）の、教師の badness が異なる手対について、高い方を高く予測できた割合（予測が同点なら 0.5） |
| `catastrophic_false_negative_rate` | 後続評価が高信頼（confidence >= high_confidence）で危険（badness または collapse >= danger_threshold）の件数のうち、予測 badness が unsafe_threshold 未満だった割合 |
| `false_positive_rate` | 教師上安全（badness < unsafe_threshold）の件数のうち、予測 badness が unsafe_threshold 以上だった割合 |
| `calibration_ece` | 予測信頼度をビンに分け、ビンごとの正答率（二値判定が教師と一致した割合）と平均信頼度の差を件数で重み付けした平均 |

held-out の性能と unseen-position の性能は、分割ごとに同じ関数を呼んで比べます。training loss だけでは採用しません。

## False negative の収集（hard mining）

`collect_hard_samples` は予測と後続評価の不一致を、既存の `kadoka::mining::collect_mistakes`（`tools/mistake_collector`）へ渡します。予測 badness が unsafe_threshold 以上なら危険、後続評価が危険なら危険として比べ、false negative は後続評価の信頼度が high_priority_confidence 以上なら高優先度にします。false positive も収集し、過剰防御を抑えるための一定割合の残し方は、データセットの Recipe で決めます。

## checkpoint metadata

`BadMoveCheckpointMetadata` は、学習済み評価器を再現するための識別子と件数を保持します。`architecture_id`、`teacher_version`、`dataset_recipe_id`、`dataset_revision`、`seed`、`enabled_heads`、学習と検証の件数が対象です。badness ヘッドの無効化と件数0は拒否します。重み（パラメータ）そのものは含めません。保存先は学習基盤の checkpoint store が担当します。

## 学習済み予測器の接続

`LearnedBadMoveEvaluator` は `BadMoveEvaluator` の I/F に、学習済みの推論関数（`BadMovePredictor`）を接続します。推論結果は `validate_evaluation` で件数・順序・値域を検査してから返します。推論関数の中身は差し替え可能で、architecture_id を交換の単位にします。

## 閾値の既定値（提案値）

既定値は提案値で、実測後に調整します（#198）。

- unsafe_threshold = 0.5、danger_threshold = 0.5: badness の値域の中央を危険と安全の境目にします。
- high_confidence = 0.9: 後続評価を高信頼とみなす下限です。
- calibration_bins = 10: 0.1 刻みで校正を見ます。

## 未実装（依存先）

- ニューラルネットなどの学習モデル本体と学習の実行（依存: 学習基盤の trainer、reference trainer）。
- 重みの保存・再開（依存: Training Checkpoint v1 と checkpoint store）。
- Dataset Registry・Training Recipe への登録と、混合比の Auto Tuning（依存: 共通 Dataset Registry、Auto Tuning）。
- 教師生成パイプライン（Multi-engine Relabeling → Blame Assignment）を教師レコードへ変換する接続（依存: relabeler、blame の出力形式の確定）。
- 学習済み評価器を実戦で使う経路と、Full Engine への組み込み（依存: #15 の経路、Score Fusion）。

## 仕様不足（#198）

次の項目は Issue 本文だけでは決まらないため、推測で実装せず未確定として残します。

- 教師生成パイプライン（Multi-engine Relabeling と Blame Assignment の出力）を教師レコードへ変換する形式。relabeler と blame の出力形式が確定するまで、変換は未実装です（依存: relabeler、blame の出力形式）。
- risk / collapse の観測マスク（どの後続評価を「観測済み」とみなすか）と、そのための horizon の既定値。現行の教師レコードは horizon と observed_mask を受け取るだけで、生成規則は定めていません。
- 採用条件の数値（catastrophic false-negative rate の上限、held-out と unseen-position の許容差）。Issue の方針どおり実測後に定義します。
- 教師生成の実装は別の枝（`claude/ai-issue-198-w47-*`）にあり、今回の枝には取り込んでいません。両者の統合は主担当が判断します。

## テスト

`tests/bad_move_learning_test.cpp`（CTest 名 `bad_move_learning_test`）で次を検証します。

- 教師レコードの契約（horizon、badness の必須、値域、空の ID、# を含む ID）。
- 未観測の risk が損失に入らないこと。
- 同じ対局の手が同じ分割に入り、同じ seed で結果が一致すること。
- 順位一致、高信頼の安全予測、安全に対する危険予測、校正誤差の手計算との一致。
- false negative が高優先度の候補になること。
- checkpoint metadata の検査。
- 学習済み予測器の出力が契約を満たさない場合に拒否されること。

## 関連

- [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- [悪手ラベル生成器 v1](../../training/BAD_MOVE_LABEL_GENERATOR_V1.md)
- [Blame Assignment v1](../../training/BLAME_ASSIGNMENT_V1.md)
- [Mistake Collector v1](../../training/MISTAKE_COLLECTOR_V1.md)
- [Multi-engine Relabeling v1](../MULTI_ENGINE_RELABELING_V1.md)
