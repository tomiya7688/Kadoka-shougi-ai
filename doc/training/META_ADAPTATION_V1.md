# 少数対局への高速適応（Meta-learning / Fast Adaptation）（v1）

- 目的: 新しい相手・ルール variant に、大量の再学習をせず少数の対局結果で適応するための、純粋な規則（事後推定・適応の強さ・上限・適応前後の比較）を定めます。Issue #272 の中核です。
- 状態: 純粋部分を実装済み（テスト付きで CMake に登録済み）。対局評価との接続と内側ループの学習は未実装です（依存: 対局評価 / 学習基盤）。
- 最終確認日: 2026-12-23
- 親ページ: [Trainer v1](TRAINER_V1.md)
- 関連: [後悔を最小化する選択（Minimax Regret）（v1）](MINIMAX_REGRET_V1.md)（少数の場合から候補を選ぶ別の方式）

> **この文書は日本語正本（canonical document）です。**

## 要約

少数の対局結果（勝ち・引き分け・負け）から、勝率の Beta 事後分布を求めます。事後平均と局数から適応の向きと強さを決め、ステップ数と 1 ステップの更新量に上限を設けます。適応後に同じ条件で得た局数と比べ、改善が十分な時だけ採用します。改善が見えない時は適応前へ戻します（安全側の既定値）。

```
事後分布   α = α0 + 勝ち + 0.5 * 引き分け、β = β0 + 負け + 0.5 * 引き分け
信頼度     c  = n / (n + k)                      （n: 総局数、k: prior_strength）
向き       d  = +1（平均 > 0.5）、-1（平均 < 0.5）、0（平均 = 0.5）
強さ       s  = min(1, 2|平均 - 0.5|) * c
ステップ   steps     = min(max_steps, n)
更新量     step_size = max_step_size * s（d = 0 のときは 0）
総更新量   |steps * step_size| <= max_steps * max_step_size
採用       適応後の局数 >= min_eval_episodes かつ 平均の差（後 - 前）>= min_gain
```

## 範囲

- 対象（実装済み）:
  - 勝率の事後推定（`posterior_of`）。事前分布は既存の `ThompsonSelector` と同じ `BetaPosterior`（`tools/pure_thompson`）を再利用する。
  - 信頼度（`confidence_of`）と適応量の計画（`plan_adaptation`）。上限は `AdaptationLimits` で与える。
  - 適応前後の比較と採否（`judge_improvement`）。
- 未実装（依存: 対局評価 / 学習基盤）:
  - 実際の対局を回して `EpisodeTally` を集める部分（対局評価）。
  - 適応量を内側ループの学習（勾配・adapter・context encoder など）へ入れる部分（学習基盤）。
  - Mahjong の opponent adaptation、Tetris の rule・piece distribution variant への適用。
  - 候補手の選択への接続（Pure/Reference 登録）。
- 方式の選択: 本文の候補（context encoder、recurrent adaptation、adapter parameters、gradient-based meta-learning）のうち、本 v1 は勝率の事後推定に基づく規則だけを扱います。勾配による適応は、学習基盤の接続後に別の単位で選びます。

## 構成

| 部品                   | 場所                                                               | 役割                           |
| -------------------- | ---------------------------------------------------------------- | ---------------------------- |
| `EpisodeTally`       | `tools/meta_adapt/include/kadoka/meta_adapt/fast_adaptation.hpp` | 少数対局の勝ち・引き分け・負けの局数           |
| `AdaptationLimits`   | 同上                                                               | ステップ数・更新量・擬似局数・事前分布の上限と既定値   |
| `AdaptationPlan`     | 同上                                                               | 適応の計画（ステップ数・更新量・向き・事後平均・信頼度） |
| `ImprovementRule`    | 同上                                                               | 改善判定の最少局数・最小改善幅              |
| `ImprovementVerdict` | 同上                                                               | 採否・改善幅・理由                    |
| 本体                   | `tools/meta_adapt/src/fast_adaptation.cpp`                       | 上記の規則の実装（乱数を使わず、同じ入力なら同じ結果）  |
| テスト                  | `tests/meta_adapt_test.cpp`（`kadoka_meta_adapt_test`）            | 式の値、上限、向き、改善判定の分岐、不正入力       |

## 既定値と根拠

| 値                   | 既定        | 根拠                                                        |
| ------------------- | --------- | --------------------------------------------------------- |
| 事前分布                | Beta(1,1) | 既存の `ThompsonSelector` と同じ（#272 の範囲で既存値を再利用）              |
| `max_steps`         | 5         | 少数対局の適応で動かし過ぎない桁。確定は #272 の実対局評価で行う                       |
| `max_step_size`     | 0.05      | 1 ステップで勝率の見積もりを大きく動かさない桁。総更新量は最大 0.25。確定は #272 の実対局評価で行う  |
| `prior_strength`    | 8         | 10 局前後で信頼度が 0.5 を超える桁。既存の類似実装に同じ値はないため、確定は #272 の実対局評価で行う |
| `min_eval_episodes` | 10        | 適応後の評価として最少限の局数。確定は #272 の実対局評価で行う                        |
| `min_gain`          | 0.05      | 事後平均で 5 ポイント未満の差は採用しない。確定は #272 の実対局評価で行う                 |

上の既定値は、実対局の評価（対局評価の接続後）で見直します。見直しは #272 の完了条件に従い、値を変えた時は本文書と既定値の表を同時に更新します。

## 安全側の扱い

- 局数 0 では適応しません（`steps = 0`）。
- 適応後の局数が足りない、または改善が `min_gain` に届かない時は `accepted = false` を返します。呼び出し側はその時に適応前のパラメータへ戻します。
- 引き分けは 0.5 勝 0.5 敗として数えます。
- 不正な設定（負の更新量、0 以下の擬似局数、1 未満の事前分布、負の改善幅）は `std::invalid_argument` で拒否します。

## テスト観点

- 事後分布: 3 勝 1 分 1 敗で α = 4.5、β = 2.5、trials = 5 になる。
- 信頼度: 0 局で 0、8 局で 0.5、局数に対して単調に増え、1 未満に収まる。
- 0 局では適応しない。
- 3 勝 0 敗の強さと更新量が式の値と一致する。
- 100 勝でもステップ数と総更新量が上限を超えない。
- 負け越しの向きは -1、五分の成績は 0 で更新しない。
- 改善判定: 局数不足・改善不足は不採用、十分な改善は採用。
- 不正な設定は拒否される。

## 後続（未実装。Issue #272 の完了条件として残す）

- 対局評価との接続（`EpisodeTally` を実際の対局から集める）。依存: 対局評価。
- 内側ループの学習との接続（適応量を context encoder・adapter・勾配のどれへ入れるか）。依存: 学習基盤。
- Mahjong の opponent adaptation と Tetris の rule・piece distribution variant への適用。
- 既定値の見直し（実対局の評価に基づく）。#272 で扱う。
