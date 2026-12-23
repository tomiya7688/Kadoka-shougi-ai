# 評価関数型AI v1

- 目的: 手作りの固定評価関数と、自信に応じて時間を配分する探索で、学習なしの基準AIを設計する。
- 状態: v1 設計（一部実装。Issue #206）
- 最終確認日: 2026-12-23

## 要約

評価関数型AIは、手作りの評価関数と強い探索を組み合わせた学習なしのAIです。固定深さや固定時間ではなく、残り時間、局面の難しさ、探索結果への自信を見て、迷う局面だけ深く読みます。学習済みの評価関数は必須にせず、評価関数学習型とは分離します。

本ページは親ページです。探索信頼度と時間配分の純粋部分は実装済みで、詳細は次のページに置きます。

- [Search Confidence v1](SEARCH_CONFIDENCE_V1.md): 探索の安定性から confidence を計算する（実装済み）
- [Adaptive Time Manager v1](ADAPTIVE_TIME_MANAGER_V1.md): soft / hard deadline の配分と打ち切り判断（実装済み）

## 境界

| 種別      | 評価関数型AI      | 評価関数+学習型AI               |
| ------- | ------------ | ------------------------ |
| 評価項目と重み | 手作りで固定する     | 学習済みモデルへ差し替え可能           |
| 学習      | 必須にしない       | Dataset と optimizer は別責務 |
| 探索基盤    | 同じ探索基盤を再利用する | 同じ探索基盤を再利用する             |
| 強さの主要因  | 探索、評価特徴、時間管理 | 学習済み評価                   |

学習器を主役にせず、局面評価と探索品質を磨きます。探索強化は評価関数型だけの専用品にしません。

## 実装状況と依存

| 項目                                          | 状態                                                                         | 依存・備考                                         |
| ------------------------------------------- | -------------------------------------------------------------------------- | --------------------------------------------- |
| Search Confidence v1（5指標の正規化と平均）            | 実装済み                                                                       | 依存なし。純粋関数                                     |
| Adaptive Time Manager v1（予算配分と打ち切り判断）       | 実装済み                                                                       | 依存なし。時計は持たず、残り時間を Runtime / MatchClock から受け取る |
| Root candidate / PV / iteration telemetry   | 未実装（依存: AlphaBetaSearch の iteration 出力の拡張）                                 | 探索本体の改修が必要                                    |
| AlphaBetaSearch の deadline / cancel 境界      | 未実装（依存: 探索本体の改修。既存の time_limit_ms は入力として存在するが、Issue 本文の現状記述のとおり時間打ち切りは未実装） | 完了 iteration への fallback を含む                  |
| Transposition Table                         | 未実装（依存: 探索本体）                                                              | position key と bound の設計が必要                   |
| Quiescence Search                           | 未実装（依存: 探索本体、局面の王手判定）                                                      | 王手中の stand-pat 禁止が必要                          |
| 千日手・連続王手                                    | 未実装（依存: 探索 history と Core / Runtime の裁定 adapter）                           | 独自ルールを作らない                                    |
| Handcrafted Evaluator と EvaluationBreakdown | 未実装（依存: Core の局面表現と評価項目の設計）                                                | MaterialEvaluator を baseline として残す            |
| Game phase                                  | 未実装（依存: Handcrafted Evaluator）                                             | 盤上 material から決定的に算出する                        |
| 対局評価・league benchmark                       | 未実装（依存: 対局評価基盤、league）                                                     | 棋力比較は実測後に判断する                                 |
| Participant Registry 接続                     | 未実装（依存: 探索本体と設定 hash の定義）                                                  | evaluator / search config hash を登録する          |

## 設計原則

- 簡単な局面では時間を使わず、迷う局面では深く読みます。
- 自信は評価値の絶対値ではなく、深さをまたいだ探索結果の安定性から測ります。
- 研究・benchmark では固定深さ・固定ノード数を決定論的な比較の正本とします。
- ルールの正しさを、棋力の改善より優先します。

## 未確定の数値

confidence の閾値、時間配分の比率、安全余裕などの既定値は、仕様が固まっていないため実測前の目安です。すべて Issue #206 に紐づけ、実測後に調整します。

## 関連

- [αβ探索 v1](../tree/ALPHA_BETA_SEARCH_V1.md): 探索の既存仕様
- [Confidence / Uncertainty Scorer v1](../CONFIDENCE_SCORER_V1.md): 学習サンプルの信頼度（本ページの探索信頼度とは別物）
