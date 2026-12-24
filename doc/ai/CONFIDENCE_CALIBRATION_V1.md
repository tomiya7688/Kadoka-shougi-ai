# Confidence 校正 / 分割 Conformal Prediction v1

- 状態: v1 仕様（ゲーム非依存の部品。対局データへの接続は未実装）
- 最終確認日: 2026-12-23
- 関連: [Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)、[RELABEL_PRIORITY_SAMPLER_V1](RELABEL_PRIORITY_SAMPLER_V1.md)、Issue #261（親 #205）

## 要約

AIが出すconfidenceを、過去の予測と実測結果から求めた正解率へ結びつけます。softmaxの値をそのまま信用度とは呼びません。本書は、次の4つを純粋な関数として提供します。

1. 校正誤差の測定（区間ごとの平均confidenceと正解率、期待校正誤差、Brier score）
2. 校正対応表の学習（過去の結果からconfidenceを正解率へ写す表）
3. 分割conformal predictionによる採用・保留・却下の判定と被覆率の測定
4. ゲーム別・閾値別の回答率、正解率、強さの関係

対局の実行や結果の保存は行いません。入力は `CalibrationSample`（ゲーム名、confidence、正解か、強さ）の一覧です。

## 範囲

- 対象: `tools/confidence_scorer/include/kadoka/confidence/confidence_calibration.hpp` と `src/confidence_calibration.cpp`。ライブラリは `kadoka_shogi_confidence_scorer` に含みます。
- 対象外: ConfidenceScorer の重み（[CONFIDENCE_SCORER_V1](CONFIDENCE_SCORER_V1.md)）、アンサンブルの不一致の計算、対局結果の収集。

## 入力と単位

| 項目 | 単位・範囲 | 用途 |
| --- | --- | --- |
| game | 任意の文字列 | ゲーム別の集計 |
| confidence | 0から1の有限値 | 校正・採用判定・閾値 |
| correct | 真偽 | 正解率、非適合度 |
| strength | 0から1の有限値（勝ち1、引き分け0.5、負け0） | 回答の強さの平均 |

0から1の外、NaN、無限大、件数0は `std::invalid_argument` で拒否します。

## 校正誤差

- confidenceを区間数 `bin_count` 個の等幅の区間へ入れます。1.0は最後の区間に入ります。
- 区間ごとに平均confidenceと正解率を求め、期待校正誤差（ECE）を「区間の件数 / 全件数 × |正解率 - 平均confidence|」の和とします。
- Brier scoreは「(confidence - 正解なら1、不正解なら0)^2」の平均です。
- 件数0の区間は平均と正解率を空（未定義）のまま残します。0の値は入れません。

## 校正対応表

- 区間ごとの校正後の正解率は `(正解数 + 1 × 全体の正解率) / (件数 + 1)` です。
- 擬似件数の1は、件数の少ない区間を全体の正解率へ少しだけ寄せるための値です。件数が多い区間の値は、ほぼ実測の正解率になります。
- 対応表は過去の結果から作ります。v1は逐次更新を行わず、呼び出し側が結果をまとめて作り直します。

## 分割 Conformal Prediction

- 非適合度は「校正後の正解率と結果（正解1、不正解0）の差の絶対値」です。
- 許容誤り率 `alpha`（0より大きく1未満）に対し、スコアを昇順に並べて `ceil((n + 1)(1 - alpha))` 番目の値を分位点とします。番号が件数を超える時の分位点は1です。
- 予測集合は「非適合度が分位点以下の結果」の集合です。
  - 正解だけなら `accept`（採用してよい）
  - 不正解だけなら `reject`（別の手段へ回す）
  - それ以外（両方か空）は `abstain`（深く探索する、などの保留）
- 較正データと評価データが交換可能であれば、正解が予測集合に入る割合は1 - alpha 以上になります。`measure_conformal_coverage` で評価データの被覆率を測ります。
- `measure_conformal_coverage_by_game` は、同じ被覆率をゲームごとに測ります。ゲーム名の順に、件数と被覆件数、被覆率を返します。

### 決めた値と根拠

| 値 | 既定 | 根拠 |
| --- | --- | --- |
| 擬似件数 | 1 | 1件分だけ全体の正解率へ寄せ、空や少数の区間で値が極端にならないようにするため |
| 番号の許容 | 1e-12 | ceilの浮動小数点誤差で番号が1つ増えないようにするため |
| bin_count | 呼び出し側が指定（1以上） | 区間数は対局数に依存するため、既定値を置かない |
| alpha | 呼び出し側が指定（0より大きく1未満） | 目的（採用の厳しさ）によって決まるため、既定値を置かない |

## ゲーム別の回答率と強さ

- `tradeoff_by_game` は、ゲーム名の順、閾値は引数の順に点を並べます。
- 閾値以上のconfidenceの予測を回答とみなし、回答率（回答数 / 全体）、回答の正解率、回答の強さの平均を求めます。
- 回答が0件の時、正解率と強さは空のまま残します。
- 閾値はconfidenceへ直接掛けます。校正後の値で比べたい時は、呼び出し側で校正してから渡します。

## 用途（利用側）

| 用途 | 利用する出力 | 状態 |
| --- | --- | --- |
| 探索予算の配分 | 校正後の正解率 | 未実装（依存: 探索制御への接続） |
| 低信頼の再評価 | `decide_conformal` の reject と abstain | 未実装（依存: [RELABEL_PRIORITY_SAMPLER_V1](RELABEL_PRIORITY_SAMPLER_V1.md) への接続） |
| fallback | `decide_conformal` の abstain | 未実装（依存: 対局時の fallback 経路） |
| model 比較 | `measure_calibration` の ECE と Brier score | 部品は実装済み。モデル間の比較の運用は未実装（依存: 実対局の結果） |
| abstention / ask-deeper-search | `decide_conformal` の abstain | 未実装（依存: 対局時の判定への接続） |

## 未実装（依存）

- 実対局の予測と結果を保存して `CalibrationSample` へ変換する処理（依存: 対局結果の収集。関連 #212、#213）。
- アンサンブルの不一致を confidence の根拠として測る処理（依存: 複数モデルの評価。関連 #212）。
- ゲーム別の coverage、accuracy、strength の実測と報告（依存: 上の2件）。ゲーム別の被覆率と、ゲーム別の回答率・正解率・強さの関数は実装済み。実対局の結果を流す処理が未実装。
- 校正対応表の定期的な作り直しと、その結果を使う探索予算・再評価への接続（依存: 利用側の実装）。

## テスト

`kadoka_confidence_calibration_test` は次を検査します。

- 手計算した期待校正誤差（0.2）とBrier score（0.28）
- 区間の正解率と校正後の正解率（擬似件数1の値）
- 分位点（0.4）、被覆率（較正データで0.8）、ゲーム別の被覆率（件数の合計が全体と一致すること）、採用・却下・保留の判定
- ゲーム名の順と閾値の順、回答が0件の時に正解率と強さが空になること
- 空の入力、区間数0、NaN、範囲外、alpha の範囲外、空の閾値の拒否
