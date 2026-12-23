# Weight Averaging v1（EMA・SWA の純粋部分）

- 目的: 長時間の自己対局学習で、重みの指数移動平均（EMA）と確率的重み平均（SWA）を計算する純粋な部分の仕様を定めます。
- 状態: 現行（v1。学習基盤との接続は未実装 #252）
- 最終確認日: 2026-12-23
- 関連: [Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md)、[Trainer v1](TRAINER_V1.md)、[Model Soup（#251）](../ai_catalog/ISSUES_251-203.md)

## 要約

`tools/weight_averaging/` の純粋関数は、EMA の更新、SWA の累積平均の更新、2つの重みの差（最大絶対値と L2 ノルム）を計算します。どれも重みのベクトルを受け取って結果を返すだけで、ファイルや学習器には触れません。学習中に実際に EMA・SWA を回すこと、latest・best と比較すること、averaged checkpoint を保存することは未実装です（依存: 学習基盤、#252）。

## 目的と範囲

- 解決する問題: Issue #252 の「学習中の checkpoint 振動を抑えるため、SWA、EMA、通常の latest、best を比較する」ための計算部分を作ります。
- 対象: EMA の減衰率つき更新、SWA の回数つき累積平均の更新、重みの差の計算、入力の検査。
- 対象外: 学習ループへの接続（#252）、league rating・old-generation regression・policy entropy・calibration による比較（#252）、averaged checkpoint と best の別保存（#252）、resume state と inference artifact の分離の実装（#252）。
- 関係: [Model Soup（#251）](../ai_catalog/ISSUES_251-203.md) は複数 checkpoint の統合を扱います。本文書は学習中の時系列の平均（EMA・SWA）だけを扱い、#251 の統合評価とは分けます。

## 式

- EMA（減衰率 `decay`、0 以上 1 未満）: 空の状態は現在の重みで初期化します。以降は `ema[i] = decay * ema[i] + (1 - decay) * current[i]` で更新します。
- SWA（取り込み回数 `count`）: 1 回目は現在の重みを平均にします。以降は `weights[i] += (current[i] - weights[i]) / (count + 1)` で更新し、`count` を増やします。取り込んだ重みの単純平均と一致します。
- 重みの差: 成分差の絶対値の最大 `max_abs` と、差ベクトルの L2 ノルム `l2` を返します。

## 既定値と根拠

- EMA の減衰率の既定値は `kDefaultEmaDecay = 0.999` です。リポジトリに既存の EMA 実装はなく、一般的な指数移動平均の桁（0.99〜0.999）に合わせました。実際の長時間学習での値は #252 の比較で決めます。
- SWA の既定値はありません。取り込み回数に上限を置かず、呼び出し側が取り込む重みを選びます（どの checkpoint を平均するかは #252 で定めます）。

## 入力と検査

| 対象                    | 検査                   | 失敗時                     |
| --------------------- | -------------------- | ----------------------- |
| `current`、`lhs`、`rhs` | 空でないこと、全成分が有限であること   | `std::invalid_argument` |
| `decay`               | 0 以上 1 未満（NaN を含まない） | `std::invalid_argument` |
| 2つの重みのサイズ             | 一致すること               | `std::invalid_argument` |
| 計算結果（差・ノルム）           | 有限であること              | `std::invalid_argument` |

失敗した場合、EMA と SWA の状態は変わりません。

## 未実装（依存: 学習基盤、#252）

- 学習ループで EMA・SWA を毎ステップ回すこと（#252）。
- latest・best・EMA・SWA を league rating、old-generation regression、policy entropy、calibration で比較する計測（#252）。
- best と averaged checkpoint を別成果物として保存すること（#252）。
- resume state（学習を再開する状態）と inference artifact（推論に使う成果物）を分けて保存する形式（#252）。

## 検証

- `tests/weight_averaging_test.cpp`（CTest 名 `weight_averaging_test`）で、EMA の初期化と更新、減衰率 0 の場合、SWA の累積平均と単純平均の一致、重みの差、不正な入力の拒否と状態の不変性を確かめます。
