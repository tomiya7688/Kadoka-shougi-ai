# 愉快なヒーロー Rule Belief v1

- 状態: v1 部分実装（純ロジック層）
- 最終確認日: 2026-12-24
- 親Issue: #330（Parent #328）

## 要約

明示的なルール命題（Rule Belief）を証拠付きで保持し、予測と環境feedbackの食い違いから命題を更新する純ロジック層を実装した。一手を勝つためのPlayと命題を区別するExperimentのどちらかとして選び、未知の優先度はSIV（期待勝率改善 / 発見コスト）で決める。学習用の相手は、レーティングではなく多様性指標で選ぶ。確定した命題は高速な合法性フィルタへコンパイルでき、未確定の命題が残る時は正式なエンジンへ戻す。

本書の範囲は、Rule Belief Graph、Counterexample更新、Rule Compiler、variant変更時の再学習（reopen）、Experiment選択（SIV）、diversity schedulerの純ロジックである。cross-game benchmark と League integration は未実装（後述）。

## 目的と非目標

- 目的: 環境feedbackから明示的なRule Beliefを構築し、勝ちに必要な未知を優先して解く。
- 非目標: 正解ルールの事前注入。初期信念は Beta(1,1) の一様な事前分布で、ゲーム固有の知識を入れない。
- 既存のmove categoryを教師の正解として扱わない。本モジュールの入力に教師ラベルは無く、戦略価値は呼び出し側が与える値である。

## 構成

| 層 | ファイル | 責務 |
| --- | --- | --- |
| Graph | `tools/rule_belief/include/kadoka/rule_belief/rule_belief.hpp` | 命題、前提、支持、反例、確定判定、コンパイル |
| 選択 | `tools/rule_belief/include/kadoka/rule_belief/experiment_selector.hpp` | SIV、情報量、Play/Experimentの切替 |
| 相手選択 | `tools/rule_belief/include/kadoka/rule_belief/diversity_scheduler.hpp` | 多様性指標による相手の選択 |
| 頑健性 | `tools/rule_belief/include/kadoka/rule_belief/robust_move.hpp` | 競合仮説ごとの評価から、頑健な手と仮説に敏感な手を区別する |
| 指標 | `tools/rule_belief/include/kadoka/rule_belief/belief_metrics.hpp` | 命題の状態別件数・不確実性（二値エントロピー）・反例と reopen の要約、較正誤差（ECE） |

CMakeターゲットは `kadoka_shogi_rule_belief`、検査は `kadoka_rule_belief_test`（ctest）。

## 契約

### 命題の信頼度と状態

- 信頼度は `(support + 1) / (support + contradictions + 2)`（Beta(1,1)の事後平均）。
- 状態は次のとおり。
  - Contested: 反例（contradictions）が1件以上ある。
  - Confirmed: 反例が無く、支持が `min_support` 以上、信頼度が `confirm_confidence` 以上、前提の命題が全て Confirmed。
  - Uncertain: それ以外。
- 前提（depends_on）は登録済みの命題だけを認める。前提が循環しないため、判定は再帰で終わる。

### 反例と再学習（variant変更への追随）

- 予測と観測が食い違うと反例になる。反例は `apply_feedback` が返す。
- 反例が `reopen_contradictions` 件に達すると、支持と反例を0に戻し `reopen_count` を増やす。古いルールを絶対視しないための処理である。

### Rule Compiler

- `compile_confirmed` は、指定kindの Confirmed かつ判定関数のある命題だけを `programs` に入れる。
- `filter_legal` は、違法と判定する関数があれば false、未コンパイルの命題があれば nullopt（正式なエンジンへ戻す）、全て合法なら true を返す。

### Play と Experiment（SIV）

- `SIV = expected_win_rate_gain / discovery_cost`。コストは正の有限値である。
- 情報量は、予測結果が異なる競合命題の組に、組のSIV平均を加えた和とする。
- `select_play_or_experiment` は、戦略損失（最善のPlayとの差）が正で予算内、情報量が下限以上の行動からExperimentを選ぶ。該当がなければ最善のPlayを選ぶ。損失0の行動はPlayとして評価し、情報量は理由として残す。

### 相手の選択（diversity scheduler）

- 多様性スコアは7指標（rule novelty、state novelty、action novelty、hypothesis disagreement、rare rule activation、strategic usefulness、style diversity）の重み付き平均で、値は [0,1]。
- held_out の相手は学習の選択から除外する。レーティングは入力に含めない。
- スコア降順、同値は相手ID昇順で決定的に選ぶ。

### 仮説間の頑健性（rule-conditioned search の純ロジック）

- 競合する仮説ごとに、各行動の評価値（`WorldScores`）を受け取る。全仮説で行動集合は同じでなければならない。
- 行動ごとに最悪値（maximin の基準）、平均、ばらつき（最大と最小の差）を求める。
- ばらつきが `sensitivity_threshold` を超える行動は `hypothesis_sensitive` とする。仮説の取り方で評価が大きく変わる手である。
- 最悪値の降順、同値は行動ID昇順で並べる。
- 閾値は呼び出し側が与える。既定値は持たず、実測後に定義する（#330）。
- 探索器の評価値の生成（既存 engine との接続）は本関数の外側であり、未実装である。

### 指標（Metrics の純ロジック）

- `summarize_beliefs` は命題の状態別件数、信頼度の二値エントロピー（ビット）の平均、現在の反例数、reopen 回数の合計を返す。空の graph では平均エントロピーを0とする。
- 二値エントロピーは `-p log2 p - (1-p) log2 (1-p)` で、p が 0 または 1 なら0、範囲外・非有限は拒否する。単位はビットとした（退けた案: 自然対数）。ビットは「確信の有無」を1以下で読めるため。
- `expected_calibration_error` は予測確率を等間隔の `bins` 区間へ入れ、区間ごとの予測平均と観測の正例率の差を件数の比で重み付けして合計する（ECE）。p = 1 は最後の区間に入れる。空の入力は0とする。
- `bins` の既定値は関数に持たせず、呼び出し側が与える。初期値は10（#330）。退けた案: 5 は区間が粗く、20 は1区間あたりの件数が少ない小規模な対局では不安定になりやすいため採らなかった。実測後に定義する（#330）。
- 入力に教師ラベルは使わず、予測確率と観測された合法性・結果だけを使う。

## 閾値（初期値）

`BeliefPolicy` と `SelectionPolicy` の既定値は初期値である（#330）。実測後に定義する。

| 名前 | 既定値 | 根拠 |
| --- | --- | --- |
| `min_support` | 5 | 件数の桁を既存の初期値に合わせた（#330） |
| `confirm_confidence` | 0.8 | 既存 `priority_sampler` の `high_confidence_threshold`（0.8）と揃えた（#330） |
| `reopen_contradictions` | 3 | 1件の反例で捨てないよう、件数の桁を既存の初期値に合わせた（#330） |
| `experiment_loss_budget` | 0.05 | 戦略損失の上限。小数の桁を既存の初期値に合わせた（#330） |
| `min_information` | 0.1 | 情報量の下限。小数の桁を既存の初期値に合わせた（#330） |

## 未実装（依存）

次の部分は Core・対局評価・学習に依存するため、本書の範囲外で未実装である。

- 予測遷移の保存（`RuleHypothesis` へ遷移の予測を持たせる）: 依存は Core の局面・遷移表現（#217）。
- 既知Coreの合法一覧を隠す設定の検証: 依存は Core adapter と Registry（#217、#330）。
- 局面からの反事実距離の計算: 依存は Core の局面表現（#217）。
- rule-conditioned search: 依存は既存 engine の改修（#330）。
- 固定条件の対局評価と League 接続: 依存は Registry と League 基盤（#330）。
- variant変更の検出: 依存は Core の variant 情報（#330）。
- cross-game benchmark: 依存は game adapter と評価基盤（#330）。

## 完了条件の状態

| 完了条件 | 状態 | 根拠 |
| --- | --- | --- |
| Rule Belief Graph | 達成（純ロジック） | `RuleBeliefGraph`、テスト `test_graph_status` |
| Experiment selector | 達成（純ロジック） | `select_play_or_experiment`、テスト `test_play_experiment` |
| counterexample engine | 部分達成 | 反例の抽出と更新は実装。近傍の反事実は `nearby_counterfactuals` で距離を呼び出し側が与える。状態からの距離計算は未実装 |
| rule-conditioned search | 部分達成 | 仮説間の頑健性判定（`evaluate_move_robustness`、テスト `test_move_robustness`）は実装。複数worldの探索器と既存 engine の接続は未実装（依存: 既存 engine の改修、#330） |
| diversity scheduler | 達成（純ロジック） | `schedule_opponents`、テスト `test_diversity` |
| Rule Compiler | 達成（純ロジック） | `compile_confirmed` / `filter_legal`、テスト `test_compiler` |
| variant adaptation | 部分達成 | 反例蓄積による reopen は実装。variant変更の検出は未実装 |
| cross-game benchmark | 未達 | 複数ゲームの game adapter と評価基盤が必要。本モジュールの外側の作業 |
| League integration | 未達 | 競技個体 Registry・League 対局への接続が必要。既存の League 基盤との統合作業 |

## テスト

`tests/kadoka_rule_belief_test.cpp` が次を検査する。

- 支持による確定、反例による競合、前提の影響、不正な登録の拒否。
- 反例の抽出、閾値での reopen、古い支持の破棄。
- 確定命題だけのコンパイル、違法判定の優先、未コンパイル時の nullopt。
- 近傍の反事実の順序（距離、行動ID）と負の距離の拒否。
- SIVの式、順位付け、コスト0の拒否。
- Play と Experiment の区別、予算超過と情報不足の扱い。
- 多様性による相手選択、held_out の除外、同点の順序、指標の範囲外の拒否。
- 仮説間の頑健な手の順位、仮説に敏感な手の印、重複仮説・行動集合の不一致・非有限値・負の閾値の拒否。
- 二値エントロピーの端点と中央（0.5）、命題の状態別件数・反例・reopen の要約、較正誤差の一致・ずれ・空入力、区間数0と範囲外の予測確率の拒否（`test_belief_metrics`）。
