# 悪手ラベル生成器 v1

- 目的: 評価の急落・駒損・玉の安全度低下から、悪手の教師候補を生成する仕様を定めます。
- 状態: 現行（v1、draft-1）
- 最終確認日: 2026-12-17

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

悪手ラベル生成器は、1つの局面と次の手の結果から、悪手の教師候補を作ります。生成するのは候補だけで、学習本体や n-step の責任追跡は行いません（それぞれ #53 と学習側の担当です）。

- 入力は、局面の識別子（game_id と ply）、評価値の前後、駒損、玉の安全度の低下量、信頼度、由来（provenance）です。
- 候補になるのは、次のいずれかの条件を満たす局面です。
  - 評価の急落が閾値以上（`eval_drop_threshold_cp`）
  - 駒損が閾値以上（`material_loss_threshold`）
  - 玉の安全度の低下が閾値以上（`king_safety_drop_threshold_cp`）
- 閾値は設定で変えられます。既定値は設計上の仮の値で、実測で調整します（仮の値: #52）。
- 閾値が負・非有限の場合は拒否します。

## 入力と出力

- 入力: `BadMoveCandidateInput`（game_id、ply、eval_before_cp、eval_after_cp、material_loss、king_safety_drop_cp、confidence、provenance）
- 出力: `BadMoveLabel`（入力の識別子、どの条件で候補になったかの理由の集合、信頼度、由来）
- 評価の急落量は `eval_before_cp - eval_after_cp` で求めます（手番の向きは入力側で揃えておく）。
- 評価値・駒損・玉の安全度低下は有限な数であること。違反は invalid_argument。

## 閾値

| 設定                            | 意味         | 既定値           |
| ----------------------------- | ---------- | ------------- |
| eval_drop_threshold_cp        | 評価の急落の閾値   | 300（仮の値: #52） |
| material_loss_threshold       | 駒損の閾値      | 1（仮の値: #52）   |
| king_safety_drop_threshold_cp | 玉の安全度低下の閾値 | 200（仮の値: #52） |

## 非対象

- n-step の blame assignment（#53）
- 学習本体と教師の利用

## テスト観点

- 評価の急落、駒損、玉の安全度低下のそれぞれから候補が出ること。
- 閾値を変えると候補の有無が変わること。
- 条件を満たさない局面は候補にならないこと。
- 不正な閾値（負、非有限）は拒否されること。

## 実装場所

- 宣言・実装: `tools/bad_move_label/`（ヘッダとソース）
- テスト: `tests/bad_move_label_test.cpp`（CMake の `bad_move_label_test`）
