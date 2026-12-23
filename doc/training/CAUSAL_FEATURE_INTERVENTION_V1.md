# Causal Feature Intervention v1

- 目的: 評価に使う特徴を1つずつ別の値へ置き換え（介入）、介入前後の評価の差から特徴ごとの因果効果を純粋関数で測る
- 状態: 純粋部分を実装済み（v1）。評価関数への接続と局面の生成は未実装
- 最終確認日: 2026-12-23

## 要約

本書は、評価に使う特徴の値を指定した特徴だけ変えたコピーを作り、判断（評価値）がどれだけ変わるかを測る `kadoka::causal_intervention` v1 を定義します。入力は特徴の並びと評価関数だけで、学習器・局面生成・外部状態には依存しません。

計算は、特徴の値の介入、介入前後の評価の差、特徴ごとの因果効果（差の絶対値の平均と最大）の3つです。因果推論を強さの保証とは扱わず、モデルの診断と説明のための測定として使います。

## 目的

material・mobility・king safety・risk・holes などの特徴と出力の相関を見るだけでは、特徴が判断を実際に動かしているかは分かりません。そこで、合法な近傍状態や synthetic intervention で判断の変化を測ります。

用途は次のとおりです。

- spurious feature の検出
- Integrated Model の補助特徴の監査
- cross-game の抽象概念の検証
- explanation と debug

## 公開の型と関数

| 名前                       | 種類  | 意味                          |
| ------------------------ | --- | --------------------------- |
| `Feature`                | 構造体 | 特徴の名前と値（値は有限値のみ）            |
| `FeatureVector`          | 型   | 局面の特徴の並び。名前は一意              |
| `Intervention`           | 構造体 | 操作する特徴の名前と置き換える後の値          |
| `InterventionPlan`       | 構造体 | 1つの特徴に試す介入値の一覧（空は不可）        |
| `CausalEffect`           | 構造体 | 特徴ごとの介入回数・差の絶対値の平均と最大       |
| `EvaluationFn`           | 型   | 特徴の並びから有限の評価値を返す評価関数（注入する）  |
| `apply_intervention`     | 関数  | 指定の特徴だけ値を変えたコピーを作る          |
| `intervention_delta`     | 関数  | 介入後の評価から基準の評価を引いた差を返す       |
| `measure_causal_effects` | 関数  | 計画された特徴ごとに、差の絶対値の平均と最大を集計する |

## 計算の規則

1. 介入は1回に1つの特徴だけを変えます。他の特徴と並び順は変えません。
2. 差は `評価(介入後) - 評価(基準)` です。集計では絶対値を使い、判断がどれだけ変わるかを測ります。向きは集計に使いません。
3. `measure_causal_effects` は基準の評価を1回だけ求め、各介入の差を計算します。結果は計画と同じ順に並びます。
4. 平均は差の絶対値の算術平均、最大は差の絶対値の最大です。`sample_count` は介入値の個数です。

## 検証と拒否する入力

次の入力は `std::invalid_argument` で拒否します。

- 特徴名が空、または1つの並びの中で重複している
- 値、介入値、評価値、評価の差が NaN または無限大
- 存在しない特徴を介入した
- 評価関数が空
- 計画の特徴名が重複している、または介入値の一覧が空

## 値の決定

本モジュールには、閾値・サンプル数の上限・既定の重みなどの数値の既定値を置きません。必要な値は呼び出し側が渡します。したがって、数値の桁を決める作業は発生しません。

## 未実装（依存: Core / 評価関数）

次の部分は本書の範囲外で、別の設計で扱います。

- 実際の評価関数（探索・評価器）への接続。`EvaluationFn` は呼び出し側が注入します。依存: Core / 評価関数
- 合法な近傍局面の生成と、局面から特徴を取り出す処理。依存: Core / 評価関数
- 「判断」を評価値ではなく着手の選択や順位で測る拡張。現在の判断は評価値のスカラーです。
- 因果効果を Auto Tuning や学習の重みへ戻すこと。本書は測定までを扱います。

## 実装と検査

- ソース: `tools/causal_intervention/include/kadoka/causal_intervention/causal_intervention.hpp` と `tools/causal_intervention/src/causal_intervention.cpp`
- テスト: `tests/causal_intervention_test.cpp`（CTest 名 `kadoka_causal_intervention_test`）
- CMake: ライブラリ `kadoka_shogi_causal_intervention`。標準ライブラリのみに依存します。

## 関連

- Issue: #265（Parent: #205）
- [評価の統合（Score Fusion）の共通I/Fと加重平均（v1）](SCORE_FUSION_V1.md)
