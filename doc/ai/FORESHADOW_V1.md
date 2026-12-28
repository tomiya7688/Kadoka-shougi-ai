# 未来人 v1

- 目的: Issue #371 の未来人（遠い未来で回収される伏線手を評価する公式AI）の評価層のうち、遅延寄与・反事実の因果・即効性の分離・安全下限・伏線スコアを、盤面に依存しない純粋な計算として定めます。
- 状態: v1 実装中（盤面に依存しない部分は実装済み。Core などの接続は未接続）
- 最終確認日: 2026-12-28
- 承認: 主担当（2026-12-23、評価式の単位。再解析以降の追加分は未承認）
- 関連: [Issue #371](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/371)、[Blame Assignment v1](../training/BLAME_ASSIGNMENT_V1.md)

## 要約

未来人は、今すぐ効く手ではなく、後で重要な局面の成立に効いた手を選ぶ公式AIです。この文書は、その中心にある評価式を定めます。手ごとの記録（`MoveCreditTrace`）は、将来の事象（`FutureEvent`）と、同じ相手方策で比べた反事実の価値差を持ちます。遅延の係数を掛けて寄与を合計し、即効性の罰則と安全下限からの罰則を引いて伏線スコアを求めます。

評価式、再解析、予測器、選択的探索、頑健性の評価、表示用の出力、指標は `tools/foreshadow`（標準ライブラリのみ）にあります。盤面、事象の検出器、描画などは接続口を通して受け取ります。

## 目的と非目標

- 目的: 遅れて意味が出る因果を持つ手を、即効性と分けて評価すること。
- 非目標: 対局の勝率の最大化、短期評価だけの選択、盤面と合法手の実装。
- 学習の扱い: 評価式は学習を含みません。予測器だけが学習します。数値は設定値であり、リーグの結果で調整する入口です。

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

評価式の数値は `ForeshadowConfig` の設定値です。次の既定値は実測前の仮の値で、Issue #371 の番号を付けています。

| 設定                   | 既定値 | 意味                           |
| -------------------- | --- | ---------------------------- |
| `min_delay`          | 4   | 有効な遅延の下限（手数） #371            |
| `max_delay`          | 40  | 有効な遅延の上限（手数） #371            |
| `immediate_lambda`   | 1.0 | 即効性の重み #371                  |
| `unsoundness_weight` | 1.0 | 安全下限より弱い手への罰則 #371           |
| `min_samples`        | 2   | 採用する反事実の標本数の下限 #371          |
| `sound_epsilon`      | 50  | sound の下限の幅（評価値と同じ単位） #371   |
| `near_equal_epsilon` | 20  | near_equal の幅（評価値と同じ単位） #371 |

自動調整（`tools/auto_tuning`）の探索空間へ渡す接続は未接続です。採用条件は、同一条件の未学習評価で固有目的が改善し、既存制約を満たすことです。閾値は実測後に定めます（Issue #371 の採用条件）。

## API

`tools/foreshadow/include/kadoka/foreshadow/foreshadow.hpp` が次を提供します。

- `delay_preference(delay, config)`: 遅延の係数を返します。
- `score_move(trace, strength_gap, config, unsoundness_weight)`: 1手の `ForeshadowBreakdown` を返します。内訳には、最早・最大の寄与の手数、遅延寄与、即効性の罰則、伏線スコア、反事実の最大因果、採用しなかった比較の件数を含みます。
- `select_foreshadow_move(candidates, preset, config)`: 安全下限の内側で伏線スコアが最大の手を返します。
- `build_foreshadow_graph(traces, config)`: 正の遅延寄与を持つ着手と将来事象の二部グラフ（`ForeshadowGraph`）を返します。連鎖の辺は再解析が追加します。事象は `(ply, kind)` で一つの節点にまとめ、同じ事象の重要度が食い違う入力は拒否します。

不正な入力（事象が着手以前、重要度が 0 から 1 の外、非有限の値、空の着手識別子、空の候補、設定の値域外）は `std::invalid_argument` にします。

再解析は `reanalysis.hpp`、探索と参照実装は `search.hpp`、出力と指標は `report.hpp` が提供します。相手依存と判定した手は `mark_opponent_dependent` で負例にします。

## 再解析（offline reanalysis pipeline）

`reanalyze_game` は、完了した棋譜の各手について次を行います。盤面に依存する処理は `ReanalysisPort` が行います。

1. 事象を検出し、遅延区間の内側にある事象だけを比較します。
1. 代替手を `max_alternatives` 件まで取り、同じ seed 列（同じ相手方策）で実際と代替の価値を比べて平均します。
1. 着手側にとって最も良い代替手との差を因果にします。
1. 回収状況（回収、未回収、打ち切り）、期限、ラベルを記録します。
1. 着手間の依存が観測できる場合は、連鎖の辺を追加します。辺は手数の小さい方から大きい方へ向くため、グラフは循環しません。

価値は先手視点で受け取り、後手の手では符号を反転します。予算（`max_replays`）か取消で止める時は、比較が終わっていない手を捨てます。

設定の既定値は、seed が 3 件、`max_alternatives` が 3、`max_replays` が 100000、`quiet_epsilon` が 30 です。すべて仮の値です（Issue #371）。

負例は、比較できる事象が無い手、代替手でも変わらない手、直後に損をして後でも効かない手、直後の価値が大きい手、相手依存の手です。

### 採用した案と退けた案

| 論点           | 採用               | 退けた案と理由                                       |
| ------------ | ---------------- | --------------------------------------------- |
| credit の帰属   | 事象ごとの反事実の差と遅延の係数 | n-step と eligibility trace は因果を区別せず、直前の手へ配るため |
| 代替手の比較       | 最も良い代替手との差       | 平均との差は、弱い代替手で因果を過大にするため                       |
| 予測器          | 遅延区間ごとのロジスティック回帰 | ニューラル網は、学習データが無い段階では検証できないため                  |
| 打ち切り（期限前の終局） | 学習と校正から除く        | 負例にすると、長い遅延ほど不当に低くなるため                        |
| 応手の集約        | 平均と最小値の混合        | 最小値だけは雑音に弱く、平均だけは脆さが隠れるため                     |
| 解析できた候補が無い時  | 強い評価の最善手を返す      | 着手なしは対局を続けられないため                              |

## 予測器と選択的探索

`ForeshadowPredictor` は、遅延区間（既定 4 分割）ごとに回収の確率を出します。学習率は 0.1、反復は 200 回です（仮の値、Issue #371）。入力は着手する直前の特徴だけで、将来の情報を含めません。校正は区間ごとの Brier score で確認します。

`foreshadow_search` は、安全下限の内側の候補を予測器の優先度順に並べ、`analysis_budget`（既定 8、仮の値、Issue #371）件まで深く読みます。入力は局面、予算、seed、version です。出力は着手、停止理由、候補ごとの trace です。

相手の応手ごとのスコアは、`(1 - w) * 平均 + w * 最小値` で集約します（`w` は 0.5、仮の値、Issue #371）。遅延寄与が正の応手の割合が 0.5（仮の値、Issue #371）未満の手は相手依存とし、頑健な手より後にします。研究用の `trap` は最大値を使い、相手依存を区別しません。

## 表示用の出力と指標

- `foreshadow_ranking` と `explain_move`: 伏線ランキングと対局後の説明文を作ります。
- `to_visualization_json`: 内訳、credit の時系列、グラフを JSON にします。棋譜上の線と曲線の描画は #323 側で行います。
- `run_benchmark`: 最初の回収の遅延、回収率、偽伏線率、頑健な割合、静かな手の割合、長期の発見数、因果の適合率、再生回数を集計します。長期の下限は 20 手です（仮の値、Issue #371）。
- `pure_references`: Issue #371 の 6 件の参照実装の名前です。

採用条件は、同一条件の未学習評価でこれらの固有指標が改善し、既存制約を満たすことです。勝率だけでは判断しません。閾値は実測後に定めます。

## テスト

`kadoka_foreshadow_test` は次を確認します。遅延の係数が区間の内側で増え、区間の外で 0 になること。遅延寄与が重要度・因果・係数の積になること。即効性の罰則が遅延寄与と分かれて残ること。標本数不足の比較が除かれること。`sound` で下限外の高スコア手が除かれること。`pure` では下限がないこと。`near_equal` の幅。同点の選び方。不正な入力の拒否。二部グラフが正の寄与だけを辺にし、同じ事象を一つの節点にまとめること、標本数不足と因果 0 の比較を辺にしないこと、重要度の食い違いを拒否すること。

`kadoka_foreshadow_pipeline_test` は、固定の接続口を使い、再解析の因果、状態、ラベル、連鎖、予算、取消、先後の反転、予測器の学習と打ち切り、探索の安全下限と頑健性、終局、空候補、参照実装、出力、指標を確認します。

## 完了条件の達成状況

- [x] FutureEvent schema、MoveCreditTrace、delayed contribution
- [x] counterfactual credit、immediate-obviousness separation
- [x] ForeshadowScore、soundness floor（3 つのプリセット）
- [x] ForeshadowGraph（着手と事象の辺、着手間の連鎖の辺）
- [x] offline reanalysis pipeline（`ReanalysisPort` より内側）
- [x] Foreshadow Predictor、selective Foreshadow Search
- [x] robust opponent-response evaluation
- [x] Pure/Reference（6 件の計算と名前の一覧）
- [x] #323 visualization（表示用データと説明文。描画は接続先）
- [x] benchmark（固有指標の集計。Rating と人の棋譜レビューはリーグ側）

## 未接続（依存）

次は接続口だけを用意し、実装していません。

- 盤面、合法手、終局判定（`ReanalysisPort`、`SearchPort`）: 依存: Core（#217）
- 深い読みと強い評価: 依存: 強い探索（#305）
- AI レジストリへの登録: 依存: #317
- 棋譜上の描画: 依存: #323
- 実際の棋譜での学習、実測、閾値の決定: 依存: 上記の接続と #302 のリーグ
- 事象の検出器と特徴抽出: 接続口（`detect_events`、`features_at`）に実装を渡します。依存: Core（#217）
- 自動調整（`tools/auto_tuning`）への探索空間の登録: 依存: 固定条件対局の評価値（#302）
