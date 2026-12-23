# Joint Experience Best Response v1

- 目的: League の共通対局データを、Main・Exploiters・Specialists の response 学習へ共有する計画と、3方式（conservative・exploration-augmented・hybrid）の学習重みを、学習に依存しない純粋計算として定めます。
- 状態: 一部実装（純粋部分のみ。学習本体と方式の比較は未実装。依存: 学習本体（offline RL 学習器）、対局評価、League 対局データの接続）
- 最終確認日: 2026-12-23
- 関連: 親 Issue #205、本 Issue #238

## 要約

JBR は、PSRO で収集した joint trajectories を複数 agent の best-response 学習へ offline RL として再利用し、sample efficiency を上げる方式です。v1 の純粋部分は、(1) 同じ軌跡プールを学習者ごとに重複なしで抽選する共有計画、(2) 収集時の行動確率と学習中の方策の確率から、step ごとの学習重みを3方式で計算する式、の2つです。学習の実行・Core の呼び出し・対局による比較は含みません。

## 対象と非対象

対象は `tools/joint_experience/joint_experience.py` の純粋関数です。非対象は次のとおりです。

- 未実装（依存: 学習本体）: offline RL の損失、Q 関数、方策の更新。
- 未実装（依存: 学習本体・Core）: Main・Exploiters・Specialists の実際の学習ループ。
- 未実装（依存: 対局評価）: 3方式の結果を同じ条件で比べる評価。
- 未実装（依存: League 対局データ）: `tools/league_dataset/export_games.py` の出力から軌跡の配列を作る変換。v1 の入力は呼び出し側が作った辞書の配列です。

## 入力データ

軌跡は次の辞書です。

- `id`: 空でない文字列。プール内で一意。
- `steps`: 1件以上の配列。各要素は `action`（空でない文字列）と `behavior_prob`（0 より大きく 1 以下の実数）を持ちます。
- `return`: 有限な実数。

不正な軌跡は `JointExperienceError` で拒否し、欠損値を補うことはしません。

## 共有計画

`plan_shared_reuse()` は、軌跡 ID のプールを学習者ごとに抽選します。学習者名と seed から学習者ごとに乱数列を作るため、同じ seed なら同じ計画になり、学習者どうしの抽選は互いに独立です。各学習者は重複なしで `per_learner` 件を受け取ります。`per_learner` が軌跡数と同じなら、全学習者が全軌跡を使います。結果には、学習者ごとの ID 一覧と、ID ごとに何人の学習者が使うかを含めます。学習者名は空でなく一意である必要があります。

## 3方式の重み

`r = target_prob / behavior_prob` を重要度比とします。`c = min(r, RATIO_CLIP_UPPER)` とし、`e = max(c, EXPLORATION_FLOOR)` とします。

| 方式                    | 重み                                          |
| --------------------- | ------------------------------------------- |
| conservative          | `c`                                         |
| exploration_augmented | `e`                                         |
| hybrid                | `HYBRID_ALPHA * c + (1 - HYBRID_ALPHA) * e` |

定数の既定値は次のとおりです。いずれも既存の類似実装が無いため、Issue #238 の本文に数値の指定が無いことを理由に、安全側の桁で置きました。

- `RATIO_CLIP_UPPER = 1.0`（#238）: 収集時より学習中の方策が好む行動の重みを 1 で頭打ちにし、重みが大きくなりすぎるのを防ぎます。
- `EXPLORATION_FLOOR = 0.1`（#238）: 収集時にほぼ出なかった行動にも最低限の重みを残します。
- `HYBRID_ALPHA = 0.5`（#238）: 両方式を等しく混ぜます。

この式は Kadoka 側の v1 の定義です。JBR 論文の損失との一致は確認していません。学習担当は、学習結果を見てこの式と定数を見直します。

## 検証

`tests/joint_experience/joint_experience_test.py` は unittest で次を検査し、CTest（`joint_experience_test`）に登録します。

- 同じ seed で同じ共有計画になること。
- 全軌跡を指定すると全学習者が全軌跡を使うこと。
- 学習者ごとの抽選に重複が無いこと。
- `per_learner` が軌跡数を超える、学習者名が重複する、軌跡が不正、方式が未知、確率が 0 以下または NaN、step 数と確率の列の長さが違う場合に拒否すること。
- 3方式の式、頭打ち、下限、混合の比率。

## 失敗時の扱い

入力の不備は `JointExperienceError` で示し、既定値で補うことはしません。学習の失敗は本モジュールの責務ではありません。
