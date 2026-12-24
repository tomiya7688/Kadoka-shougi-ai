# 内部表現の診断（Mechanistic Probing / Representation Diagnostics）（v1）

- 目的: モデルの内部表現に、駒の位置・玉の安全度・機動力などの性質が線形に読み取れるかを診断する純粋部分の仕様を定めます。Issue #289 の中核です。
- 状態: 一部実装（線形プローブの評価・診断結果の検査・保留出しと交差検証・群単位の交差検証・世代間の診断の判定を、テスト付きで CMake に登録済み）。NN の内部表現の取得、性質の正解ラベルの生成、Core への接続は未実装（依存: 学習基盤 / Core。#289）。
- 最終確認日: 2026-12-24

> **この文書は日本語正本（canonical document）です。**

## 要約

内部表現から性質を線形に読み出せるか（線形プローブ）を、最小二乗の重みと、学習データ上の決定係数・正答率で測ります。結果は、モデルの正しさの証明ではなく、世代比較・negative transfer・feature collapse の診断に使う値として扱います。学習に含めないデータ（保留出し）や交差検証で測ると、学習データ上の値より汎化の度合いが分かります。群単位の分割で同じ対局・局面の漏れを防ぎ、世代間の negative transfer・feature collapse を判定します。判定のしきい値は仮の値で、実データで見直します（#289）。今回実装したのは純粋部分だけで、内部表現の取得と学習は後続です。

## 範囲

| 項目                            | 状態                 |
| ----------------------------- | ------------------ |
| 線形プローブの評価（最小二乗・決定係数・正答率）      | 実装済み               |
| 診断結果の検査（件数一致・有限値・正答率の範囲）      | 実装済み               |
| NN の内部表現（Raw / Integrated）の取得 | 未実装（依存: 学習基盤。#289） |
| 性質（機動力・玉の安全度・駒損など）の正解ラベルの生成   | 未実装（依存: Core。#289） |
| Core への接続と局面単位の診断の実行          | 未実装（依存: Core。#289） |
| 学習と評価を分けた汎化の診断（保留出し・交差検証）     | 実装済み（分け方は呼び出し側。#289） |
| 別局面・別対局単位での分け方（群単位の交差検証）      | 実装済み（群の鍵は呼び出し側が決める。既定値は doc/ai/REPRESENTATION_PROBE_DEFAULTS_V1.md。#289） |
| 世代間の診断（negative transfer・feature collapse の判定） | 実装済み（しきい値は仮の値。#289） |
| 実データでのしきい値・群の鍵の決定      | 未実装（後続。#289）       |

## 構成

- `kadoka::representation_probe`（`tools/representation_probe/`）: `ProbeSample`・`ProbeResult`・`ProbeScore`・`CrossValidationResult`・`evaluate_linear_probe`・`verify_probe_result`・`evaluate_held_out_probe`・`cross_validate_linear_probe`・`assign_fold_ids`・`assign_group_fold_ids`・`cross_validate_grouped_probe`・`prediction_variance_ratio`・`judge_probe_transfer`（`ProbeDiagnosis`・`DiagnosisThresholds`）。
- `kadoka::minimax_regret::solve_linear_system`（`tools/minimax_regret/include/kadoka/minimax_regret/linear_solver.hpp`）: 連立一次方程式の解法。#374 の RegretPredictor が使っていた部分を共通部品へ移し、両者で共用します（重複させない）。
- CMake: `kadoka_shogi_representation_probe`（依存は `kadoka_shogi_minimax_regret` のみ。Core には依存しない）と、テスト `kadoka_representation_probe_test`。

## 方式

1. 特徴（内部表現の値）と正解ラベル（性質の値）の組を入力とします。
2. 先頭に定数項 1 を置いた正規方程式 `X^T X w = X^T y` を組み、共通の解法（部分枢軸付きガウスの消去法）で重み `w` を求めます。罰則（リッジ）は設けず、純粋な最小二乗とします。
3. 学習データの各件について予測値を求め、次の 2 つを返します。
   - 決定係数 `R² = 1 - (残差平方和 / 偏差平方和)`。
   - 正答率。予測値と正解をそれぞれ四捨五入した値が一致した件数の割合（0 以上 1 以下）。
4. 正解の分散が 0（全件同じ正解）の場合は、決定係数を定義できないため、予測が正解と一致すれば 1、そうでなければ 0 とします。
5. 保留出し（`evaluate_held_out_probe`）: 学習データだけで重みを求め、学習に含めない評価データで決定係数と正答率を測ります。決定係数の分母は評価データ自身の平均です。
6. 群単位の交差検証（`cross_validate_grouped_probe`）: 群の鍵（呼び出し側が決める ID）の初出順に群番号を振り、群番号を分割数で割った余りを分割番号とします（`assign_group_fold_ids`）。同じ群は同じ分割に入るため、群をまたぐ漏れが起きません。群の数が分割数以上でなければ拒否します。
7. 世代間の診断（`judge_probe_transfer`）: 予測値の母分散と正解の母分散の比（`prediction_variance_ratio`）が下限未満なら FeatureCollapse、前の世代に対する決定係数の下がりが上限を超えれば NegativeTransfer、それ以外は Stable とします。しきい値の既定値は仮の値（#289）で、理由は doc/ai/REPRESENTATION_PROBE_DEFAULTS_V1.md に書きます。
8. 交差検証（`cross_validate_linear_probe`）: 件数の順に `i % fold_count` で分割番号を割り当て（`assign_fold_ids`、乱数は使いません）、分割ごとに保留出しを行い、決定係数と正答率の平均を返します。分割数は 2 以上で件数以下とします。

## 検査

- `cross_validate_grouped_probe` は、鍵の件数の不一致・分割数が2未満または群の数超過を `invalid_argument` で拒否します。
- `judge_probe_transfer` は、しきい値・ばらつきの比が負または非有限のとき `invalid_argument` で拒否します。

- `evaluate_linear_probe` は、件数 0・特徴の数 0・特徴の数の不一致・非有限値を `invalid_argument` で拒否します。特徴が共線などで正規方程式が特異なときは `runtime_error` を投げます（件数が特徴の数に対して不足する場合も含む）。
- `evaluate_held_out_probe` は、評価データの件数 0・特徴の数の不一致・非有限値を `invalid_argument` で拒否します（学習データの特異より先に検査します）。
- `cross_validate_linear_probe` は、分割数が 2 未満または件数超過のとき `invalid_argument` で拒否します。
- `verify_probe_result` は、予測値の件数が入力の件数と一致すること、重み・予測値・決定係数が有限であること、正答率が 0 以上 1 以下であることを確かめます。

## 規則

- 値の根拠: 特異の判定しきい値は、共通の解法（`solve_linear_system`）の「最大絶対値 × 次元 × 機械イプシロン」をそのまま使います（#374 の既存実装の桁に合わせる）。
- 未実装の部分は、上の範囲の表に Issue 番号 #289 を付けて残します。

## 未解決事項（#289）

- NN の内部表現の取得（Raw / Integrated）と、学習基盤との接続。
- 性質の正解ラベルの生成（Core 由来の機動力・玉の安全度・駒損など）。
- 群の鍵の具体的な定義と、実データでのしきい値の決定（既定値は仮の値。#289）。
- #273 の hypernetwork の成果は main に存在しないため、この作業では参照していません。
