# 正則化 Nash 動力学（Regularized Nash Dynamics）による探索なしの非搾取的方策（v1）

- 目的: 探索を使わず、搾取されにくい方策（Policy）を作る別系統の baseline の計算核を定めます。Issue #225 の「完全再現より、regularized equilibrium-seeking の思想をテンプレート化する」方針に従い、正則化 Nash 更新・搾取可能性・自己対戦の更新制御を、標準ライブラリだけで実装します。
- 状態: 計算核を実装済み（正則化 Nash 更新、搾取可能性、相手に対する搾取、自己対戦の更新制御。テストを CMake に登録済み）。Core（局面の合法手・終局）への接続、学習データの生成、league での rating・exploitability の記録、Mahjong などへの適用は未実装（後述の「待っている前提」）。
- 最終確認日: 2026-12-23
- 関連: [後悔を最小化する選択（Minimax Regret）（v1）](MINIMAX_REGRET_V1.md)（場合ごとの後悔による別の堅牢化）

> **この文書は日本語正本（canonical document）です。**

## 要約

DeepNash は、ゲーム理論の正則化（参照方策への引き寄せ）を入れた自己対戦の更新で、探索なしに強い方策を学習しました（論文: arXiv:2206.15378）。本方式は、その更新式を有限の二人零和行列ゲームで計算できる形にします。方策 x は、相手 y に対する行動価値 q = A y を使い、参照方策 ref へ引き寄せながら確率を移します。

```
τ        = step_size * regularization            （0 以上 1 以下）
x'[a]   ∝ x[a]^(1-τ) * ref[a]^τ * exp(step_size * q[a])
搾取可能性(x) = game_value - min_j Σ_i x[i] * A[i][j]
```

搾取可能性は、相手が最良応答した時に方策が失う量です。対称な零和ゲームでは価値を 0 とします。搾取可能性が閾値以下になれば収束とします。

## 範囲

- 対象（実装済み）:
  - 利得行列（`PayoffMatrix`）: 行が自分、列が相手。検証付きの生成と行優先の保持。
  - 行動価値・期待利得・最良応答の値（`action_values`・`expected_payoff`・`best_response_value`）。
  - 搾取可能性（`exploitability`）: 相手の純粋戦略すべての中での最悪。`exploitability_against`: 既知の相手方策 y に対する最良応答との差。
  - 正則化 Nash 更新の 1 ステップ（`regularized_nash_update`）。τ = 0 で乗法更新（mirror descent）、τ = 1 で参照方策に行動価値の指数を掛けたもの。
  - 自己対戦の更新制御（`run_self_play`）: 反復上限・収束判定・履歴（搾取可能性の列）・不正なオプションの拒否。
- 対象外（後続）:
  - Core（`kadoka_shogi_core`）の局面・合法手への接続。行列ゲームは局面から作らない。
  - 学習器（ネットワークによる方策・価値の近似）、学習データの生成、チェックポイントの保存。
  - league での rating・搾取可能性・対戦相性の記録。Mahjong の robust policy への適用。
  - 探索を使う方式との比較の実験（search-heavy Full Engine との比較）。

## 構成

| 部品                                                  | 場所                                                                      | 役割                                                |
| ----------------------------------------------------- | ------------------------------------------------------------------------- | --------------------------------------------------- |
| `PayoffMatrix`                                        | `tools/regularized_nash/include/kadoka/regularized_nash/regularized_nash.hpp` | 利得行列                                          |
| `action_values` / `expected_payoff`                   | 同上                                                                      | 行動価値と期待利得                                  |
| `best_response_value` / `exploitability_against`      | 同上                                                                      | 最良応答の値と、既知の相手に対する搾取              |
| `exploitability`                                      | 同上                                                                      | 相手の最良応答に対する搾取可能性                    |
| `regularized_nash_update`                             | 同上                                                                      | 正則化 Nash 更新の 1 ステップ                        |
| `run_self_play` / `RegularizedNashOptions` / `RegularizedNashResult` | 同上                                                       | 自己対戦の更新制御                                  |

ソースは `tools/regularized_nash/src/regularized_nash.cpp` です。CMake の対象は `kadoka_shogi_regularized_nash`（核のライブラリ、標準ライブラリのみに依存）と、`kadoka_regularized_nash_test`（CTest 登録）です。

## 不変条件と検証

- 方策は確率単体（非負・和 1）です。範囲外・長さ違い・非有限の入力は `std::invalid_argument` で拒否します。
- 参照方策のすべての要素は正です（0 を含むと引き寄せ先が無くなるため）。
- `step_size * regularization` は 1 以下です。学習率は 0 より大きく、正則化は 0 以上です。
- 閉形式との一致（正則化 0 の指数重み、τ = 0.5 の幾何平均、確率 0 の行動が戻らないこと）をテストで確かめます。
- じゃんけんの自己対戦で、非一様な初期方策から一様な Nash 方策へ収束すること、同じ入力から同じ結果になること、反復上限で止まることをテストで確かめます。

## 待っている前提（Issue #225 の後続）

- Core 接続: 局面から相手方策つきの行動価値を作る口（`PayoffMatrix` の作成元）。Core の合法手と局面遷移は既存部品で足りますが、行列ゲームとして近似する方式を決める必要があります。
- 学習器: 方策と価値をネットワークで近似する学習器。参照方策（pure な方策の再利用か、学習中の平均）の決め方が未定です。
- league 接続: rating と並べて搾取可能性・対戦相性を記録する場所（league の記録仕様に項目を足す判断が必要です）。
- Mahjong など別ゲームへの適用: 行列の作り方（行動集合の定義）は対象ゲームごとに決めます。
