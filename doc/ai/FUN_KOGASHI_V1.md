# フンコロガシ v1

- 目的: Issue #342 のフンコロガシ（間宮久夢流・入玉志向の Oddball 公式AI）について、実装済みの評価項と未実装の範囲を定めます。
- 状態: v1 の純粋数式のみ実装（Engine adapter・Registry・対局は未着手）
- 承認: 未承認（主担当の判断待ち）
- 最終確認日: 2026-12-23

## 要約

フンコロガシは、間宮久夢流を主戦法とし、玉を敵陣へ運んで入玉を勝利へ変換することを狙う AI です。棒玉は玉を運ぶ輸送技術の一つで、目的ではありません。v1 では、入玉の価値・玉の能動性・王手の代償（CheckTax）・前進経路・戦法の同一性・制約付き目的・λ の調整入口を、局面に依存しない純粋な数式として `kadoka::kogashi` に実装します。数式の重みと閾値は暫定値で、Issue #342 の確定値ではありません。暫定値の行には #342 を書きます。

## 前提の確認

| 前提                             | main 上の部品                                                                                                              | 判定      |
| ------------------------------ | ---------------------------------------------------------------------------------------------------------------------- | ------- |
| #217 Core（履歴・合法手・終局判定）         | `engine/include/kadoka/engine.hpp`（SearchRequest・SearchHistoryView）、`movegen.hpp`（generate_legal_moves）、`terminal.hpp` | 満たす     |
| 純粋アルゴリズムの雛形                    | `tools/pure_tabu_search` など                                                                                            | 満たす     |
| Engine adapter・Registry・固定条件対局 | 本 Issue 用には未作成                                                                                                         | 未実装（次段） |

## 目的と非目標

- 目的: 戦法の同一性（間宮久夢流）を保ったまま、勝率を最大化する制約付き最適化の数式を持つこと。
- 非目標: 戦法の放棄。同一性を外れる手は制約違反として選ばないこと。
- 非目標: 勝率だけで設計変更を正当化すること。採用は同一条件の未学習評価で固有目的が改善することを条件にします。

## 評価項

| 項      | 式                                                                | 実装関数                    |
| ------ | ---------------------------------------------------------------- | ----------------------- |
| 入玉の価値  | 正の7項の和 × positive − 負の3項の和 × negative                            | `entering_king_value`   |
| 玉の能動性  | 正の6項の和 × positive − 負の4項の和 × negative                            | `active_king_value`     |
| 王手の代償  | 期待される強制玉手数 + 主導権喪失 + 経路の乱れ + 詰みの危険増加                             | `check_tax`             |
| 前進の判定  | 前進の価値が CheckTax を上回る時だけ押す（同点は押さない）                               | `should_push_forward`   |
| 経路     | 前進・護衛・支配・退路 − 王手・詰み・遮断                                           | `corridor_score`        |
| 同一性    | 玉の前進距離 + 前線の期間 + 玉の寄与                                            | `identity_score`        |
| 制約付き目的 | 同一性を外れる、または安全性が floor 未満の手は除外。それ以外は WinValue + λ × IdentityScore | `constrained_objective` |
| λ の調整  | λ + lambda_step × signal を λmin〜λmax に収める                        | `adjust_lambda`         |

重みは `KyumuWeights`（既定 1.0）で、`ObjectiveConfig` は λ と安全性の下限を持ちます。

## 状態・区分

- Kyumu State（13個）、Dung Beetle State（11個）、Dataset bucket（12個）、Provenance layer（6個）を列挙型で持ちます。
- 層（provenance）は、原典由来と AI 生成派生を区別するための印です。生成棋譜を絶対の正解として扱いません。

## 暫定値（Issue #342）

| 名前                              | 既定値  | 理由                           |
| ------------------------------- | ---- | ---------------------------- |
| `KyumuWeights::positive`        | 1.0  | #342 暫定: 確定値が未定のため、全項を等しく扱う  |
| `KyumuWeights::negative`        | 1.0  | #342 暫定: 確定値が未定のため、全項を等しく扱う  |
| `ObjectiveConfig::lambda`       | 0.1  | #342 暫定: 同一性の重みの初期値。リーグで調整する |
| `ObjectiveConfig::lambda_min`   | 0.0  | #342 暫定: λ の下限               |
| `ObjectiveConfig::lambda_max`   | 1.0  | #342 暫定: λ の上限               |
| `ObjectiveConfig::lambda_step`  | 0.01 | #342 暫定: リーグの1回の信号で動かす幅      |
| `ObjectiveConfig::safety_floor` | 0.5  | #342 暫定: 戦術的安全性の下限           |

λ を動かす信号（勝率と同一性の重み付け）の規則は #342 で未確定です。v1 では呼び出し側が -1〜1 の値を与えます。

## 完了条件の達成状況

- [x] ActiveKingValue（数式のみ）
- [x] Check Economy（CheckTax と前進判定の数式のみ）
- [x] Forward Corridor（経路スコアの数式のみ）
- [x] Identity Constraint（同一性の制約と制約付き目的）
- [ ] King-Forward Territory（局面からの項の算出が未実装。#342）
- [ ] Escort System（護衛の局面評価が未実装。#342）
- [ ] Mate Horizon（詰み探索の予算増加が未実装。#342）
- [ ] Tactical Retreat / Second Advance（退却と再進軍の判定が未実装。#342）
- [ ] Anti-Bougyoku population（対策相手の集団が未実装。#342）
- [ ] Constrained Supremacy benchmark（Engine 対局が未実装。#342）
- [ ] Pure/Reference（参照 Engine が未実装。#342）
- [ ] #323 Oddball visualization（未実装。#342）
- [ ] Merry Slime stress-test integration（未実装。#342）

未達の理由は、局面からの項の算出（Core 上の盤面解析）と Engine adapter が次段の作業だからです。v1 の数式は、その入力として使う契約を先に固定します。

## 検証

- `tests/fun_kogashi_terms_test.cpp` が、各式の値、範囲外と NaN の拒否、同点で押さないこと、制約違反の除外、λ の上下限を確かめます。
