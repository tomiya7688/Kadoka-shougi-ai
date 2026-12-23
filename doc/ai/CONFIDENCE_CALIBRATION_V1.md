# Confidence Calibration v1

- 状態: v1 仕様（純粋部分）
- 最終確認日: 2026-12-23
- 親: Issue #261（Conformal / Calibrated Confidence）
- 関連: [Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)

## 要約

AIが出すconfidence（確からしさ）は、そのまま実際の当たる割合とは限りません。本仕様は、予測確率と実際の結果の組から、確率の区間ごとに実測の割合を求め、予測確率を実測の割合へ補正する純粋な計算を定めます。対象は「区間分け」「区間の最小件数の扱い」「補正後の確率の計算」だけです。実際の対局データの収集と Core・学習基盤への接続は未実装です（依存: 対局評価 / 学習基盤、Issue #261）。

## 目的と利用

ScorerのDefaultConfidenceScorerが出すconfidenceは、探索・評価指標の単純平均です。その値が実際の当たりとどれだけ合うかは、対局の実測で確かめる必要があります。本計算は、その実測のデータを受け取り、区間ごとの実測の割合を返します。

利用側は、ConfidenceResult.confidence（0から1）を予測確率として`fit_calibration`に渡し、得た較正表を`calibrate_confidence`に渡します。Scorerの計算は変えず、同じ値を再利用します。

## 入力と出力

| 要素                               | 型・範囲       | 意味                    |
| -------------------------------- | ---------- | --------------------- |
| CalibrationSample.predicted      | 有限値、0以上1以下 | 予測確率                  |
| CalibrationSample.observed       | bool       | 実際に当たったならtrue         |
| CalibrationOptions.bin_count     | 1以上        | 等幅区間の数。既定値10          |
| CalibrationOptions.min_bin_count | 1以上        | 区間を補正に使うための最小件数。既定値30 |

区間の添字は floor(predicted × bin_count) で、予測確率1.0は最後の区間に入ります。各区間は、件数、予測の平均、実測の割合、補正に使えるかを持ちます。

## 規則

1. 区間ごとの件数が`min_bin_count`以上の区間だけを`usable`とします。
2. `calibrate_confidence`は、予測確率が入る区間が`usable`なら、その区間の実測の割合を返します。
3. `usable`でない区間は、予測確率をそのまま返します。件数の少ない実測の割合は信用しないという安全側の動作です。
4. 期待誤差（ECE）は、件数で重み付けした |予測の平均 − 実測の割合| の和です。使えない区間も含めて求めます。

## 既定値の根拠

Issue #261 は、区間数と最小件数の値を定めていません。既存の類似実装（minimax_regret の `calibrate_regret`）には区間分けがありません。そのため、期待誤差の一般的な定義に合わせて区間数を10とし、件数の目安として30を採用しました。どちらも対局評価の結果で見直します（Issue #261）。

## エラー

| 条件                             | 例外                    |
| ------------------------------ | --------------------- |
| 較正データが空                        | std::invalid_argument |
| bin_count または min_bin_count が0 | std::invalid_argument |
| 予測確率がNaN、無限大、0未満、1超            | std::invalid_argument |
| 区間が空の較正表での補正                   | std::invalid_argument |

## 未実装

- 実際の対局データの収集（依存: 対局評価、Issue #261）
- Core・学習基盤への接続（依存: 学習基盤、Issue #261）
- 区間数と最小件数の実測による決定（依存: 対局評価、Issue #261）
- 区間の件数が足りない時の隣接区間との統合（Issue #261）

## 検証

`tests/kadoka_confidence_calibration_test.cpp`で、区間の振り分けと実測の割合、期待誤差、最小件数の扱い、境界値（0と1.0）、不正入力の拒否、既存のDefaultConfidenceScorerの出力を入力にする接続を確かめます。
