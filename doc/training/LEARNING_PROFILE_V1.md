# 学習プロファイル（Learning Profile）v1

- 目的: 学習のある AI ごとに、学習プロファイルの必須項目を設計書に書かせ、書かれていない AI を学習対象にしないための形式と検査を定義します。
- 状態: 現行（v1）
- 最終確認日: 2026-12-25
- 関連: [League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)、[League Learning Trigger v1](LEAGUE_LEARNING_TRIGGER_V1.md)、[League Dataset Export v1](LEAGUE_DATASET_EXPORT_V1.md)

## 要約

学習のある AI は、それぞれ学習プロファイル（JSON）を持ちます。プロファイルには、AI の目的、採用判定に使う指標、同一条件での未学習との比較、採用の基準、学習データと評価データの分け方、学習器の種類を書きます。`tools/league_learning/learning_profile.py` は、この必須項目が揃っているかを検査します。

学習器は AI ごとに違うため、この仕様では学習器を1つに決めません。学習器の種類は各 AI のプロファイルの `learner.kind` に明記します。`learner.kind` が空または `undecided` の AI は学習器が未選定とみなし、学習対象にしません。

## 目的と範囲

- 解決する問題: Issue #428 の「学習のある AI それぞれについて学習プロファイルを設計書に書き、書かれていない AI は学習対象にしない」を、形式と検査で確かめられるようにします。
- 対象: 必須項目の定義、必須項目の検査（不備の理由の一覧）、CLI による合否の判定。
- 対象外: 学習器の実装、各 AI のプロファイルの中身の作成、学習の起動。

## 必須項目

プロファイルは JSON のオブジェクトです。次の項目は必須で、欠けていたり条件を満たさなかったりすると不備になります。既定値は作りません。

| 項目              | 条件                                                                                            | 内容                                                              |
| --------------- | --------------------------------------------------------------------------------------------- | --------------------------------------------------------------- |
| `ai_id`         | 空でない文字列                                                                                       | 対象の AI の識別子です。                                                  |
| `purpose`       | 空でない文字列                                                                                       | AI の存在目的です。                                                     |
| `target_metric` | `win_rate` または `time_forfeit_rate` のいずれか（[Adoption Gate](LEAGUE_LEARNING_ADOPTION_V1.md) の指標） | 目的指標です。未知の指標名は不備です。                                             |
| `comparison`    | オブジェクト。`opponents` は空でないリスト、`conditions` は空でない文字列                                             | 同一条件の未学習の AI との評価です。`opponents` は比べる相手、`conditions` は同一条件の内容です。 |
| `adoption`      | オブジェクト。`metric` は `target_metric` と同じ値、`min_gain` は 0 以上の数、`min_games` は 1 以上の整数              | 採用の基準です。`min_gain` は改善量の下限、`min_games` は両方の側に必要な最少局数です。         |
| `data`          | オブジェクト。`source` は空でない文字列、`holdout` は学習に使わない評価データの説明（空でない文字列）                                  | 学習データの出どころ（`source`）と、学習に使わない評価データ（`holdout`）です。                |
| `learner`       | オブジェクト。`kind` は空でない文字列。`undecided` と空文字は不備、`none` は学習なしの AI として許可                             | 学習器の種類です。学習器の名前を書きます。学習しない AI は `none` と書きます。                   |

不明な追加キーは不備にしません。将来の拡張を許すためです。

## 学習対象の扱い

- `learner.kind` が空または `undecided` の AI は、学習器が未選定です。検査で不備になり、学習対象にしません。
- `learner.kind` が `none` の AI は、学習を行わない AI です。検査では合格します。
- 学習器の種類は AI ごとに決めて、プロファイルに書きます。検査は学習器の種類の中身を判断しません。
- プロファイルが無い AI、または検査に合格しないプロファイルの AI は、学習対象にしません。

## 検査と CLI

`tools/league_learning/learning_profile.py` は次の動作をします。

- `validate_profile(profile)`: 不備の理由を日本語の一覧で返します。一覧が空なら合格です。理由には項目名を含めます。
- CLI: `python3 tools/league_learning/learning_profile.py --profile <profile.json>` で、ファイルのプロファイルを検査します。

| 終了コード | 意味                                    |
| ----- | ------------------------------------- |
| 0     | 合格。標準出力に `OK` を出します。                  |
| 1     | 不備。不備の理由を標準エラーに出します。                  |
| 2     | 読み込み失敗（ファイルを読めない、JSON でない、オブジェクトでない）。 |

## プロファイルの例

次の例は形式の説明用です。`learner.kind` が `undecided` のため、検査では不備になります。学習器を選んだ後は、実際の学習器の名前に書き換えます。

```json
{
  "ai_id": "example-ai",
  "purpose": "例として、学習のある AI の目的を書きます。",
  "target_metric": "win_rate",
  "comparison": {
    "opponents": ["baseline-ai"],
    "conditions": "同じ対局設定で、学習前の版と比べます。"
  },
  "adoption": {
    "metric": "win_rate",
    "min_gain": 0.02,
    "min_games": 100
  },
  "data": {
    "source": "league games.jsonl から書き出した学習用データ",
    "holdout": "学習に使わない直近の対局"
  },
  "learner": {
    "kind": "undecided"
  }
}
```

この例は、`learner.kind` が `undecided` のため `learning_profile.py` の検査で不備になります。これは仕様どおりです。

## 未対応

- 学習器の実装と、学習器の選定そのもの（AI ごとに決め、各 AI の設計書で扱います）。
- 各 AI のプロファイルの中身の作成（AI ごとに作ります）。
- 学習の起動と、学習対象の一覧の自動作成。
- プロファイルの内容の意味的な妥当性（指標の値の大きさ、比較相手の適切さなど）の検査。
