# Mistake Collector v1

- 状態: v1 仕様
- 最終確認日: 2026-12-28

## 要約

安全判定と後続評価の結果が食い違ったサンプルを、再学習候補として収集します。不一致の種類を分類し、後続評価の信頼度で収集するかを決め、優先度を付けます。悪手評価の予測と後続の観測から判定入力を作り、収集結果を JSONL の記録にできます。悪手評価そのものの計算と再学習の実行は行いません。

## 目的と範囲

安全判定が「安全」と出したのに後続評価では危険だった局面（false negative）は、危険を見逃した事例なので、再学習で優先して扱います。逆に「危険」と判定したのに後続評価では安全だった局面（false positive）も、候補として記録します。

対象は、判定入力の作成、候補の選定、記録の直列化です。悪手評価の計算、後続評価の実行、再学習、保存先の決定は対象外です。

## 分類

| 安全判定 | 後続評価 | 種類             |
| ---- | ---- | -------------- |
| 安全   | 安全   | 一致（収集しない）      |
| 危険   | 危険   | 一致（収集しない）      |
| 安全   | 危険   | false negative |
| 危険   | 安全   | false positive |

## 判定入力の作成

`make_judgement_cases` は、1手ごとに予測と観測を突き合わせて `JudgementCase` を作ります（`judgement_adapter.hpp`、CMake の `kadoka_mistake_judgement`）。

| 項目 | 作り方 |
| --- | --- |
| 安全判定 | [BadMoveEvaluator](../ai/katai_yatsu/BAD_MOVE_EVALUATOR_V1.md) の `badness` が `unsafe_badness` 未満なら安全、以上なら危険 |
| 後続評価 | [悪手ラベル生成器](BAD_MOVE_LABEL_GENERATOR_V1.md) がラベルを付ければ危険、付けなければ安全 |
| 後続評価の信頼度 | 観測入力の `confidence` |

呼び出し側は、予測と観測が同じ着手のものを組にします。

`unsafe_badness` の既定値は、安全手選択の `SafetySelectionConfig::unsafe_threshold`（0.5、仮の値: #71）をそのまま参照します。採用理由は、収集する「安全と判定した手」が、実際の選択で安全扱いした手と一致するためです。収集専用の閾値を別に推定する案は退けました。選択時の判定と食い違う false negative が記録されるためです。選択側の閾値を変えた場合は、同じ値を渡してください。

収集の下限（0.6）と高優先度の下限（0.9）も仮の値です（#71）。合成データでの推定は、信頼度の正しさを仮定した値がそのまま返るため行っていません。実測の後続評価がそろった時点で較正します。

## 収集と優先度

1. 後続評価の信頼度が `min_confidence` 未満の不一致は収集せず、`skipped_low_confidence` に数えます。境界の値は収集します。
2. 収集した不一致の優先度は次のとおりです。
   - false negative で、信頼度が `high_priority_confidence` 以上のものを `high` にします。
   - それ以外は `normal` にします。
3. 一致したサンプルは `agreed` に数えます。

## 入力と例外

- 出所（`dataset_id`、`dataset_revision`、`sample_id`）は空であってはならず、同じ出所を2回与えると `std::invalid_argument` です。
- 信頼度と閾値は有限かつ0以上1以下でなければなりません。`high_priority_confidence` は `min_confidence` 以上である必要があります。違反は `std::invalid_argument` です。

## 出力の並び

収集結果は出所の順（`dataset_id`、`dataset_revision`、`sample_id` の辞書順）に並べます。入力の順番には依存しません。

## 記録の形式

`serialize_mistakes_jsonl` は、収集結果を1件1行の JSON にします。順序は入力のままです。

```json
{"schema":"kadoka.mistake","schema_version":1,"dataset_id":"d","dataset_revision":"r","sample_id":"s","kind":"false_negative","priority":"high","observed_confidence":0.95}
```

盤面は複製しません。元の局面は出所の3つの識別子で参照します。

## 未接続と未実装

- 学習 BadMoveEvaluator の予測の供給と、記録を hard sample として読み込む処理は、#198 の実装後に接続します。
- 対局からの予測と観測の収集、記録の保存先の決定は、Full Engine（#200）側で接続します。
- 出所の詳細（参加者、対局設定など）は、TrainingRecord（#6）で扱います。

## テスト

`kadoka_mistake_collector_test` は、分類、信頼度の閾値、false negative の優先度、件数の内訳と整列、不正な閾値・信頼度・出所の拒否を確認します。

`kadoka_mistake_judgement_test` は、判定入力への変換、閾値の境界、不正な入力の拒否、収集から JSONL 記録までの通し、文字列のエスケープを確認します。
