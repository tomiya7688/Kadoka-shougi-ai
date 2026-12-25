# 未来人 v1

- 目的: Issue #371 の未来人（遠い未来で回収される伏線手を評価する公式AI）の評価層のうち、遅延寄与・反事実の因果・即効性の分離・安全下限・伏線スコアを、盤面に依存しない純粋な計算として定めます。
- 状態: v1 実装中（評価式と選択の第1単位。完了条件の残りは後続単位）
- 最終確認日: 2026-12-25
- 承認: 主担当（2026-12-23、差分と検査を確認）
- 関連: [Issue #371](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/371)、[Blame Assignment v1](../training/BLAME_ASSIGNMENT_V1.md)

## 要約

未来人は、今すぐ効く手ではなく、後で重要な局面の成立に効いた手を選ぶ公式AIです。この文書は、その中心にある評価式を定めます。手ごとの記録（`MoveCreditTrace`）は、将来の事象（`FutureEvent`）と、同じ相手方策で比べた反事実の価値差を持ちます。遅延の係数を掛けて寄与を合計し、即効性の罰則と安全下限からの罰則を引いて伏線スコアを求めます。

純粋な評価式は `tools/foreshadow`（標準ライブラリのみ）にあります。局面の検出、反事実の再解析、探索、予測器、可視化は後続単位です。

## 目的と非目標

- 目的: 遅れて意味が出る因果を持つ手を、即効性と分けて評価すること。
- 非目標: 対局の勝率の最大化、将来事象の検出、反事実の再生成、学習による予測。
- 学習の扱い: 本単位の評価式は学習を含みません。数値は設定値であり、リーグの結果で調整する入口です（後述）。

## 入力の型

- `FutureEvent {ply, kind, importance}`: 将来の事象。`importance` は 0 以上 1 以下です。`kind` は Issue #371 の候補（詰み、駒得の変動、成り、突破、玉の逃げ道の制限、筋の開通、要点の支配、戦術の型、成功した捨て駒、入玉、引き分けの逃げ、評価値の大きな変動）です。検出器は交換可能で、この単位には含めません。
- `CounterfactualObservation {event, actual_value, counterfactual_value, samples}`: 実際の履歴と代替の履歴の事象の価値です。`CausalCredit = actual_value - counterfactual_value` とします。`samples` は同一相手方策で比べた対局や seed の数です。単一の読み筋（PV）を因果の証拠にしないため、複数 seed の平均を渡すことを前提にします。
- `MoveCreditTrace {move_id, ply, immediate_effect, observations}`: 1手の記録です。`immediate_effect` は指した直後の効果です。事象の手数は着手より後である必要があります。

## 評価式

1. 遅延の係数（`delay_preference`）: 遅延 `k = event.ply - ply` について、区間 `[min_delay, max_delay]` の内側で `(k - min_delay + 1) / (max_delay - min_delay + 1)` とします。区間の外は 0 です。通常の割引とは逆に、区間内で遅いほど大きくなります。上限を超えた遅延の価値を 0 にするのは、遅ければ無限に良いとしないためです。
1. 遅延寄与: `DelayedContribution = sum(importance * CausalCredit * DelayPreference(k))`。標本数が `min_samples` 未満の比較は採用せず、件数を `rejected_observations` に数えます。
1. 即効性の分離: `ImmediatePenalty = lambda * max(0, immediate_effect)`、`Foreshadowness = DelayedContribution - ImmediatePenalty`。正の即効果だけに罰則を掛けます。即座に損をした手は、安全下限と罰則で別に扱います。
1. 安全下限からの罰則: `UnsoundnessPenalty = weight * max(0, BestEval - StrongEval(a))`。
1. 伏線スコア: `ForeshadowScore = Foreshadowness - UnsoundnessPenalty`。

同じ最終価値なら、今すぐ +300 になる手より、今は +20 で 25 手後に重要性が出る手が高くなります。

## 研究プリセットと安全下限

候補の集合は、`StrongEval(a) >= BestEval - epsilon` の手です。

| プリセット        | 候補の下限                   | 罰則の重み                | 用途         |
| ------------ | ----------------------- | -------------------- | ---------- |
| `pure`       | なし（全候補）                 | 0                    | 伏線の純粋な研究   |
| `sound`      | `sound_epsilon` 以内      | `unsoundness_weight` | 実戦寄りの公式候補  |
| `near_equal` | `near_equal_epsilon` 以内 | `unsoundness_weight` | 近似最善の中から選ぶ |

候補の中で伏線スコアが最大の手を選びます。同点は一覧で先の候補を選びます。乱数は使わず、同じ入力には同じ手を返します。

## 数値の設定（仮の値）

すべての数値は `ForeshadowConfig` の設定値です。次の既定値は実測前の仮の値で、Issue #371 の番号を付けています。

| 設定                   | 既定値 | 意味                           |
| -------------------- | --- | ---------------------------- |
| `min_delay`          | 4   | 有効な遅延の下限（手数） #371            |
| `max_delay`          | 40  | 有効な遅延の上限（手数） #371            |
| `immediate_lambda`   | 1.0 | 即効性の重み #371                  |
| `unsoundness_weight` | 1.0 | 安全下限より弱い手への罰則 #371           |
| `min_samples`        | 2   | 採用する反事実の標本数の下限 #371          |
| `sound_epsilon`      | 50  | sound の下限の幅（評価値と同じ単位） #371   |
| `near_equal_epsilon` | 20  | near_equal の幅（評価値と同じ単位） #371 |

自動調整（`tools/auto_tuning`）の探索空間へ渡す接続は後続単位です。採用条件は、同一条件の未学習評価で固有目的が改善し、既存制約を満たすことです。閾値は実測後に定めます（Issue #371 の採用条件）。

## API

`tools/foreshadow/include/kadoka/foreshadow/foreshadow.hpp` が次を提供します。

- `delay_preference(delay, config)`: 遅延の係数を返します。
- `score_move(trace, strength_gap, config, unsoundness_weight)`: 1手の `ForeshadowBreakdown` を返します。内訳には、最早・最大の寄与の手数、遅延寄与、即効性の罰則、伏線スコア、反事実の最大因果、採用しなかった比較の件数を含みます。
- `select_foreshadow_move(candidates, preset, config)`: 安全下限の内側で伏線スコアが最大の手を返します。
- `build_foreshadow_graph(traces, config)`: 正の遅延寄与を持つ着手と将来事象の二部グラフ（`ForeshadowGraph`）を返します。事象は `(ply, kind)` で一つの節点にまとめ、同じ事象の重要度が食い違う入力は拒否します。

不正な入力（事象が着手以前、重要度が 0 から 1 の外、非有限の値、空の着手識別子、空の候補、設定の値域外）は `std::invalid_argument` にします。

## テスト

`kadoka_foreshadow_test` は次を確認します。遅延の係数が区間の内側で増え、区間の外で 0 になること。遅延寄与が重要度・因果・係数の積になること。即効性の罰則が遅延寄与と分かれて残ること。標本数不足の比較が除かれること。`sound` で下限外の高スコア手が除かれること。`pure` では下限がないこと。`near_equal` の幅。同点の選び方。不正な入力の拒否。二部グラフが正の寄与だけを辺にし、同じ事象を一つの節点にまとめること、標本数不足と因果 0 の比較を辺にしないこと、重要度の食い違いを拒否すること。

## 完了条件の達成状況

- [x] FutureEvent schema（`FutureEvent`、`FutureEventKind`）
- [x] MoveCreditTrace と delayed contribution（遅延係数と寄与の合計）
- [x] counterfactual credit（`CounterfactualObservation` の因果差と標本数の検査）
- [x] immediate-obviousness separation（即効性の罰則を遅延寄与と分けて保持）
- [x] ForeshadowScore と soundness floor（3 つのプリセット）
- [x] ForeshadowGraph（着手と事象の二部グラフ。正の遅延寄与だけを辺にする。着手同士の連鎖は未実装。理由: 入力に着手間の因果がない）
- [ ] offline reanalysis pipeline（未実装。後続単位。依存: 盤面の再解析と事象の検出器）
- [ ] Foreshadow Predictor と selective Foreshadow Search（未実装。後続単位。理由: 学習データの生成が前提）
- [ ] robust opponent-response evaluation（未実装。後続単位。理由: 複数の相手応手の再評価が前提）
- [ ] Pure/Reference の登録、#323 の可視化、benchmark（未実装。後続単位）

## 仕様不足（#371）

次は、他の Issue の未実装部分に依存するため、本単位では実装しません。推測の値は置きません。

- 着手同士の連鎖（a_1 -> a_7 -> event）: 依存: 再解析パイプラインの着手間の因果情報
- offline reanalysis pipeline: 依存: Core（#217）の盤面・合法手と、事象の検出器
- Foreshadow Predictor: 依存: 再解析で作る学習データ
- selective Foreshadow Search: 依存: Core（#217）の合法手と強い探索（#305）
- robust opponent-response evaluation: 依存: 複数の相手応手の再評価
- Pure/Reference の登録: 依存: AI レジストリ（#317）
- #323 の可視化: 依存: 棋譜表示 GUI（#323）
- benchmark: 依存: 上記の評価経路の完成

## 未対応

- 将来事象の検出、反事実の再生成、対局の再解析は対象外です。呼び出し側が値を渡します。
- 盤面・合法手への依存はありません。Core（#217）との接続は、検出器を実装する後続単位で行います。
- 自動調整への接続、棋譜上の表示（#323）は後続単位です。
