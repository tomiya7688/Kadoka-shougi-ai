# Search Confidence v1

- 目的: 探索結果の安定性から、現在の選択手への信頼度（confidence）を決定的に計算する。
- 状態: v1 仕様（実装済み。Issue #206）
- 最終確認日: 2026-12-23

## 要約

Search Confidence は、root の評価差、best move の安定度、score の安定度、PV の一致率、完了深さの5指標を 0 から 1 へ正規化し、単純平均した値です。confidence は勝率ではなく、現在の探索で選んだ手が追加探索で変わりにくいかの目安です。評価値の絶対値だけは使いません。

## 入力

| 入力                              | 単位・範囲                                                | 正規化                     |
| ------------------------------- | ---------------------------------------------------- | ----------------------- |
| root_margin_cp                  | centipawn、0 以上の有限値                                   | margin / (margin + 100) |
| best_move_changes と window_size | 変化回数と直近の iteration 数（window_size は 1 以上、変化回数以下であること） | 1 - 変化回数 / window_size  |
| score_delta_cp                  | depth を増やした時の score 変動の絶対値、0 以上                      | 1 / (1 + delta / 100)   |
| pv_match_ratio                  | 前回と今回の PV 先頭数手の一致率、0 以上 1 以下                         | そのまま使う                  |
| completed_depth                 | 完了した iteration の深さ（ply）、0 以上                         | depth / (depth + 8)     |

尺度 100 cp と 8 ply は、既存の confidence scorer の候補差と深さの尺度に合わせました（#206）。window_size の既定値 4 は実測前の目安です（#206）。

## 出力

各指標の正規化値（root_margin、best_move_stability、score_stability、pv_stability、completion）と、それらの単純平均 confidence を返します。5指標の重みは等しく、固定式で計算するため、同じ入力からは同じ結果になります。

## 不正入力

非有限値、負の差や変動、PV 一致率の範囲外、window_size が 0、best_move_changes が window_size を超える場合、尺度が正でない場合は std::invalid_argument で拒否します。

## 実装

- 実装: tools/search_confidence（ライブラリ kadoka_shogi_search_confidence）
- テスト: tests/kadoka_search_confidence_test.cpp（CTest の kadoka_search_confidence_test）

## 未実施（依存）

- root 候補の評価値と PV を探索から取り出す処理（依存: AlphaBetaSearch の iteration telemetry）
- 追加探索後に best move が変わった率による校正（依存: 対局評価・固定深さ benchmark）。閾値と重みは校正後に再定義する。

## 関連

- [評価関数型AI v1](EVALUATION_FUNCTION_AI_V1.md)
- [Adaptive Time Manager v1](ADAPTIVE_TIME_MANAGER_V1.md)
