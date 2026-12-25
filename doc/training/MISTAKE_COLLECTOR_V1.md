# Mistake Collector v1

- 状態: v1 仕様
- 最終確認日: 2026-12-25

## 要約

安全判定と後続評価の結果が食い違ったサンプルを、再学習候補として収集します。不一致の種類を分類し、後続評価の信頼度で収集するかを決め、優先度を付けます。判定の計算や再学習の実行は行いません。

## 目的と範囲

安全判定が「安全」と出したのに後続評価では危険だった局面（false negative）は、危険を見逃した事例なので、再学習で優先して扱います。逆に「危険」と判定したのに後続評価では安全だった局面（false positive）も、候補として記録します。

対象は、判定結果の一覧から候補を選ぶ処理です。安全判定の計算、後続評価の実行、再学習、保存先の決定は対象外です。

## 分類

| 安全判定 | 後続評価 | 種類             |
| ---- | ---- | -------------- |
| 安全   | 安全   | 一致（収集しない）      |
| 危険   | 危険   | 一致（収集しない）      |
| 安全   | 危険   | false negative |
| 危険   | 安全   | false positive |

## 収集と優先度

1. 後続評価の信頼度が `min_confidence` 未満の不一致は収集せず、`skipped_low_confidence` に数えます。境界の値は収集します。
2. 収集した不一致の優先度は次のとおりです。
   - false negative で、信頼度が `high_priority_confidence` 以上のものを `high` にします。
   - それ以外は `normal` にします。
3. 一致したサンプルは `agreed` に数えます。
4. 閾値の既定値（`min_confidence` 0.6、`high_priority_confidence` 0.9）は仮の値です。理由と確定の手順は [MISTAKE_COLLECTOR_THRESHOLDS_V1.md](../ai/katai_yatsu/MISTAKE_COLLECTOR_THRESHOLDS_V1.md) を参照してください（#71）。

## 入力と例外

- 出所（`dataset_id`、`dataset_revision`、`sample_id`）は空であってはならず、同じ出所を2回与えると `std::invalid_argument` です。
- 信頼度と閾値は有限かつ0以上1以下でなければなりません。`high_priority_confidence` は `min_confidence` 以上である必要があります。違反は `std::invalid_argument` です。

## 出力の並び

収集結果は出所の順（`dataset_id`、`dataset_revision`、`sample_id` の辞書順）に並べます。入力の順番には依存しません。

## 未実装

- 収集結果の保存形式（JSONL など）と、保存先の決定は対象外です。
- 出所の詳細（参加者、対局設定など）は、TrainingRecord（#6）で扱います。
- 後続評価の結果から `JudgementCase`（安全判定と後続評価の組、信頼度）を作る処理は未実装（依存先: #16 統合の対局評価、#323 GUI）です。信頼度の算出は未実装（依存先: #217 盤面の特徴量）です。
- 収集結果を学習の入力に流す処理は未実装（依存先: #66 学習基盤、実行器）です。学習は実行していません。

## テスト

`kadoka_mistake_collector_test` は、次を確認します（#71）。

- 分類（一致と false negative / false positive）。
- 信頼度の閾値。`min_confidence` ちょうどの値は収集し、その直下は `skipped_low_confidence` に数えます。
- false negative の優先度。`high_priority_confidence` ちょうどの値は `high`、その直下は `normal` です。false positive は信頼度が高くても `normal` です。
- 件数の内訳と整列。入力の順に依存せず、出所（`dataset_id`、`dataset_revision`、`sample_id`）の順に並びます。
- 不正な入力の拒否。閾値の範囲外・非有限・大小関係の逆転、信頼度の範囲外・非有限、出所の3つの識別子のどれかが空、同じ出所の重複を `std::invalid_argument` にします。
- 出所の重複の判定。`sample_id` が同じでも `dataset_id` や `dataset_revision` が違えば重複にせず、両方を収集します。
