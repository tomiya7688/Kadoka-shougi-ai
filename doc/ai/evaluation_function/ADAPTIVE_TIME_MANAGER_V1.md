# Adaptive Time Manager v1

- 目的: 1手の探索時間を、残り時間、局面の複雑度、confidence から決めて打ち切る。
- 状態: v1 仕様（純粋部分を実装済み。Issue #206）
- 最終確認日: 2026-12-23

## 要約

Adaptive Time Manager は、soft deadline と hard deadline を決めるとともに、iteration の完了ごとに続行か停止かを判断します。hard deadline は絶対に超えない停止境界で、到達時は探索中の iteration を破棄し、最後に完了した iteration を返します。soft deadline は「十分考えた」境界で、confidence が閾値以上なら終了します。時計は持たず、残り時間は Runtime / MatchClock から受け取ります。

## 予算配分

1. 残り時間から安全余裕 50 ms を差し引きます。残りが余裕以下なら利用可能時間は 0 です。
2. 探索ごとの上限があれば、利用可能時間をそれ以下に抑えます。
3. hard deadline は利用可能時間とします。
4. 複雑度 c（0 から 1）を比率 0.2 + (0.6 - 0.2) * c へ線形に写し、soft deadline = floor(利用可能時間 * 比率) とします。

複雑度が高い局面ほど soft deadline が遅くなり、より長く考えます。数値 50 ms、0.2、0.6 は実測前の目安で、Issue #206 に紐づけます。

## 打ち切り判断

| 条件（上から順に判定）                               | 判断                                           |
| ----------------------------------------- | -------------------------------------------- |
| 経過時間 >= hard deadline                     | kHardDeadline（停止。探索中の iteration は呼び出し側が破棄する） |
| 経過時間 >= soft deadline かつ confidence >= 閾値 | kSoftConfident（停止）                           |
| それ以外                                      | kContinue（続行）                                |

confidence の閾値は 0.7 で、実測前の目安です（#206）。hard deadline は他の条件より優先します。

## 不正入力

残り時間や経過時間が負、複雑度や confidence が範囲外、探索上限が 0 以下、予算の soft が hard を超える、設定が範囲外の場合は std::invalid_argument で拒否します。

## 実装

- 実装: tools/search_time_manager（ライブラリ kadoka_shogi_search_time_manager）
- テスト: tests/kadoka_search_time_manager_test.cpp（CTest の kadoka_search_time_manager_test）

## 未実施（依存）

- 探索本体の deadline 確認（一定 node 間隔での時計確認と、未完了 iteration の破棄）（依存: AlphaBetaSearch の deadline / cancel 境界）
- hard deadline 超過数 0 の実測と、time forfeit の記録（依存: 対局評価基盤）
- fixed-time と confidence-aware の同一持ち時間での比較（依存: 対局評価基盤・league benchmark）

## 関連

- [評価関数型AI v1](EVALUATION_FUNCTION_AI_V1.md)
- [Search Confidence v1](SEARCH_CONFIDENCE_V1.md)
