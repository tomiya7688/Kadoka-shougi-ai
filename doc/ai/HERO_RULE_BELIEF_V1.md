# 愉快なヒーロー Rule Belief v1

- 状態: v1 部分実装（純ロジック層）
- 最終確認日: 2026-12-20
- 親Issue: #330（Parent #328）

## 要約

明示的なルール仮説（Rule Belief）を証拠付きで保持し、予測と環境feedbackの食い違いから仮説を更新する純ロジック層を実装した。一手を勝つためのPlayと仮説を区別するExperimentのどちらかとして選び、未知の優先度はSIV（期待勝率改善 / 発見コスト）で決める。学習用の相手は、レーティングではなく多様性指標で選ぶ。確定した仮説は高速な合法性フィルタへコンパイルでき、未確定の仮説が残る時は正式なエンジンへ戻す。

本書の範囲は、Rule Belief Graph、Counterexample更新、Rule Compiler、variant変更時の再学習（reopen）、Experiment選択（SIV）、diversity schedulerの純ロジックである。cross-game benchmark と League integration は未実装（後述）。

## 目的と非目標

- 目的: 環境feedbackから明示的なRule Beliefを構築し、勝ちに必要な未知を優先して解く。
- 非目標: 正解ルールの事前注入。初期信念は Beta(1,1) の一様な事前分布で、ゲーム固有の知識を入れない。
- 既存のmove categoryを教師の正解として扱わない。本モジュールの入力に教師ラベルは無く、戦略価値は呼び出し側が与える値である。

## 構成

| 層 | ファイル | 責務 |
| --- | --- | --- |
| Graph | `tools/rule_belief/include/kadoka/rule_belief/rule_belief.hpp` | 仮説、前提、支持、反例、確定判定、コンパイル |
| 選択 | `tools/rule_belief/include/kadoka/rule_belief/experiment_selector.hpp` | SIV、情報量、Play/Experimentの切替 |
| 相手選択 | `tools/rule_belief/include/kadoka/rule_belief/diversity_scheduler.hpp` | 多様性指標による相手の選択 |

CMakeターゲットは `kadoka_shogi_rule_belief`、検査は `kadoka_rule_belief_test`（ctest）。

## 契約

### 仮説の信頼度と状態

- 信頼度は `(support + 1) / (support + contradictions + 2)`（Beta(1,1)の事後平均）。
- 状態は次のとおり。
  - Contested: 反例（contradictions）が1件以上ある。
  - Confirmed: 反例が無く、支持が `min_support` 以上、信頼度が `confirm_confidence` 以上、前提の仮説が全て Confirmed。
  - Uncertain: それ以外。
- 前提（depends_on）は登録済みの仮説だけを認める。前提が循環しないため、判定は再帰で終わる。

### 反例と再学習（variant変更への追随）

- 予測と観測が食い違うと反例になる。反例は `apply_feedback` が返す。
- 反例が `reopen_contradictions` 件に達すると、支持と反例を0に戻し `reopen_count` を増やす。古いルールを絶対視しないための処理である。

### Rule Compiler

- `compile_confirmed` は、指定kindの Confirmed かつ判定関数のある仮説だけを `programs` に入れる。
- `filter_legal` は、違法と判定する関数があれば false、未コンパイルの仮説があれば nullopt（正式なエンジンへ戻す）、全て合法なら true を返す。

### Play と Experiment（SIV）

- `SIV = expected_win_rate_gain / discovery_cost`。コストは正の有限値である。
- 情報量は、予測結果が異なる競合仮説の組に、組のSIV平均を加えた和とする。
- `select_play_or_experiment` は、戦略損失（最善のPlayとの差）が正で予算内、情報量が下限以上の行動からExperimentを選ぶ。該当がなければ最善のPlayを選ぶ。損失0の行動はPlayとして評価し、情報量は理由として残す。

### 相手の選択（diversity scheduler）

- 多様性スコアは7指標（rule novelty、state novelty、action novelty、hypothesis disagreement、rare rule activation、strategic usefulness、style diversity）の重み付き平均で、値は [0,1]。
- held_out の相手は学習の選択から除外する。レーティングは入力に含めない。
- スコア降順、同値は相手ID昇順で決定的に選ぶ。

## 閾値（仮の値）

`BeliefPolicy` と `SelectionPolicy` の既定値はすべて仮の値である（#330）。実測後に定義する。

## 完了条件の状態

| 完了条件 | 状態 | 根拠 |
| --- | --- | --- |
| Rule Belief Graph | 達成（純ロジック） | `RuleBeliefGraph`、テスト `test_graph_status` |
| Experiment selector | 達成（純ロジック） | `select_play_or_experiment`、テスト `test_play_experiment` |
| counterexample engine | 部分達成 | 反例の抽出と更新は実装。近傍の反実仮想は `nearby_counterfactuals` で距離を呼び出し側が与える。状態からの距離計算は未実装 |
| rule-conditioned search | 未達 | 探索器と仮説の接続が必要。探索側（既存 engine）の改修を伴うため次の作業とする |
| diversity scheduler | 達成（純ロジック） | `schedule_opponents`、テスト `test_diversity` |
| Rule Compiler | 達成（純ロジック） | `compile_confirmed` / `filter_legal`、テスト `test_compiler` |
| variant adaptation | 部分達成 | 反例蓄積による reopen は実装。variant変更の検出は未実装 |
| cross-game benchmark | 未達 | 複数ゲームの game adapter と評価基盤が必要。本モジュールの外側の作業 |
| League integration | 未達 | 競技個体 Registry・League 対局への接続が必要。既存の League 基盤との統合作業 |

## テスト

`tests/kadoka_rule_belief_test.cpp` が次を検査する。

- 支持による確定、反例による競合、前提の影響、不正な登録の拒否。
- 反例の抽出、閾値での reopen、古い支持の破棄。
- 確定仮説だけのコンパイル、違法判定の優先、未コンパイル時の nullopt。
- 近傍の反実仮想の順序（距離、行動ID）と負の距離の拒否。
- SIVの式、順位付け、コスト0の拒否。
- Play と Experiment の区別、予算超過と情報不足の扱い。
- 多様性による相手選択、held_out の除外、同点の順序、指標の範囲外の拒否。
