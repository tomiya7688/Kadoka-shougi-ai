# かたいやつ用 悪手教師データ生成 v1

- 目的: 対局記録から悪手の教師行を作り、対局単位の分割と、安全判定と後続評価の不一致（false negative / false positive）の収集を行う手順を定めます（#198）。
- 状態: 教師データ生成（純粋部分）は実装済み（テスト付き、CMake に登録済み）。学習 BadMoveEvaluator 本体（BadnessHead・損失・checkpoint metadata・評価指標）は未実装（依存: 学習基盤、#198）。
- 最終確認日: 2026-12-23
- 親ページ: [悪手ラベル生成器 v1](../../training/BAD_MOVE_LABEL_GENERATOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

悪手の教師データは、対局記録の局面ごとの観測から作ります。悪手候補の判定は既存の `generate_bad_move_labels`（悪手ラベル生成器）に任せ、本書の担当は次の3点です。

- 候補になった局面だけを教師行にし、深刻度（0以上1未満）を教師の badness とします。候補にならなかった局面は負例にせず、件数だけ数えます。
- 全局面を対局単位で学習・検証・テストに分け、同じ対局の局面が複数の分割に入らないようにします。
- 後続評価の観測（崩壊したか）がある局面について、候補を「危険」、非候補を「安全」とみなして不一致を集めます。安全と判定したのに崩壊した局面（false negative）は高優先度の hard sample です。

学習モデル本体は本書の範囲外です（依存: 学習基盤、#198）。

## 入力

対局記録の局面ごとに `BadMoveTeacherRecord` を1件渡します。

| 項目                             | 意味                                      |
| ------------------------------ | --------------------------------------- |
| game_id / ply                  | 対局の識別子と手数。(game_id, ply) は一意でなければならない   |
| eval_before_cp / eval_after_cp | 着手前後の評価値（手番側の向き、cp）                     |
| material_loss                  | 駒損量                                     |
| king_safety_drop_cp            | 玉の安全度の低下量（cp）                           |
| confidence                     | 悪手候補の入力の信頼度（0以上1以下）                     |
| provenance                     | 入力の由来（league・selfplay・外部棋譜など）           |
| observed_collapse              | 後続評価で崩壊したか。未観測（`nullopt`）は負例にも不一致にも使わない |
| observed_confidence            | 後続評価の信頼度（0以上1以下。観測がある時だけ使う）             |

## 処理

1. 出所 ID（dataset_id・dataset_revision）が空でないことを確かめ、(game_id, ply) の重複と空の対局 ID を拒否します。
2. 各局面を `BadMoveCandidateInput` にして `generate_bad_move_labels` へ渡します。閾値は `BadMoveThresholds` に従います。
3. 候補の局面だけを `BadMoveTeacherRow` にします。`target_badness` は深刻度（`severity`）です。
4. 全局面を `split_by_game` で分割します。レコード ID は「対局 ID#手数」とし、分割の乱数初期値（seed）と比率を設定で指定します。
5. 後続評価の観測がある局面を `collect_mistakes` で収集します。候補は「危険」、非候補は「安全」として突き合わせます。

## 設定の既定値

| 設定            | 既定値                             | 根拠                                          |
| ------------- | ------------------------------- | ------------------------------------------- |
| 悪手候補の閾値       | 評価急落 300 cp、駒損 1、玉の安全度低下 200 cp | 悪手ラベル生成器の既定値。実測で調整する（#52）                   |
| 分割比率          | 学習 0.8、検証 0.1、テスト 0.1           | `SplitRatios` の既定値                          |
| 分割の乱数初期値      | 198                             | 再現用の固定値。値は本Issue番号と同じだが、意味はない（#198）         |
| 不一致の収集の信頼度の下限 | 0.6                             | `MistakeThresholds` の既定値                    |
| 高優先度にする信頼度の下限 | 0.9                             | `MistakeThresholds` の既定値（false negative のみ） |

## 不一致と hard mining

- 予測は規則ベースの教師判定（候補なら危険、非候補なら安全）です。学習 Evaluator が入ると、この予測を学習モデルの出力に置き換えます。
- false negative（予測が安全、観測が危険）は高優先度です。信頼度が 0.9 以上なら高優先度、0.6 以上 0.9 未満なら通常優先度で収集します。
- false positive（予測が危険、観測が安全）も同じ規則で収集し、過剰防御を抑える材料にします。
- 信頼度が下限未満の不一致は収集せず、件数だけ数えます。

## 非対象

- 学習モデル本体（BadnessHead・risk・collapse の head、損失関数、checkpoint metadata、評価指標の計算）は未実装（依存: 学習基盤、#198）。
- risk・collapse の教師行は v1 では作りません。risk・collapse の head は学習基盤と合わせて後続で定めます（#198）。
- Blame Assignment 本体と崩壊イベントへの変換は既存の `tools/blame` を使い、本書では実装しません。
- Dataset Recipe の混合比と Auto Tuning は [かたいやつ用 Dataset Recipe v1](../../training/KATAI_DATASET_RECIPE_V1.md) に従い、本書では決めません。

## テスト

`tests/bad_move_teacher_test.cpp`（CTest 名 `bad_move_teacher_test`）で次を検証します。

- 候補だけが教師行になり、非候補は負例にならず件数に数えられる。教師行の深刻度は0以上1未満。
- 同じ対局の局面は同じ分割に入る。分割の件数の合計がレコード数と一致する。
- 安全と判定して崩壊した局面は高優先度の false negative になる。未観測の局面は収集に含まれない。
- 信頼度が下限未満の不一致は収集せず、件数に数える。
- 同じ入力と設定なら同じ結果になる。
- 重複する (game_id, ply)、空の対局 ID、空の出所、不正な信頼度・観測信頼度・閾値・分割比率は拒否する。

## 実装場所

- 宣言・実装: `tools/bad_move_teacher/`（ヘッダとソース）
- テスト: `tests/bad_move_teacher_test.cpp`（CMake の `bad_move_teacher_test`）
- 依存: `tools/bad_move_label/`（候補の生成）、`tools/dataset_split/`（対局単位の分割）、`tools/mistake_collector/`（不一致の収集）
- 参照評価器（学習不要の I/F 実装）: [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)

## 関連

- [悪手ラベル生成器 v1](../../training/BAD_MOVE_LABEL_GENERATOR_V1.md)
- [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- [かたいやつ用 Dataset Recipe v1](../../training/KATAI_DATASET_RECIPE_V1.md)
