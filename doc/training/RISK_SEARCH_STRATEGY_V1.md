# 危険度を重視する探索戦略（最悪ケース・CVaR）（v1）

- 目的: 相手の応手ごとの評価から、平均より厳しい応手を重視する危険度つきの評価を作る交換可能な `RiskSearchStrategy` の仕様を定めます。参照実装として最悪ケース（`WorstCaseStrategy`）と条件付きVaR（`CvarStrategy`）を置きます。
- 状態: 実装済み（テスト付き、CMake に登録済み）。`BadMoveEvaluator` との接続（adapter `apply_bad_move_risk`）も実装済みで、テストは `kadoka_bad_move_risk_adapter_test` です。学習による閾値の実測と対局評価による採用判定は未実装（依存先: 学習基盤と対局評価、Issue #54）です。型の定義は [BAD_MOVE_EVALUATOR_V1.md](../ai/katai_yatsu/BAD_MOVE_EVALUATOR_V1.md) にあります。
- 最終確認日: 2026-12-25
- 親ページ: [着手選択器（Move Selector）の共通I/Fと2方式（v1）](MOVE_SELECTOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

候補手の良し悪しを、相手のすべての応手に対する評価の平均だけで決めると、一度でも大きく崩れる応手を見落とします。`RiskSearchStrategy` は、応手ごとの評価の列を1つの値にまとめます。評価は手番側から見て高いほど良いとします。最悪ケースは最も悪い応手の評価を返します。CVaR は、最も悪い alpha の割合の応手の平均を返します。alpha = 1 のときは平均と同じになります。

## 範囲

- 対象: `RiskSearchStrategy` の共通I/F、最悪ケース、CVaR、候補手の選択（`select_safest`）、不正入力の拒否。
- 対象: `BadMoveEvaluator` との接続（本版の節で定める adapter）。
- 対象外: 応手の生成と評価（多段の探索木）、学習による危険度の推定。

## インターフェース

| 名前                              | 役割                                                           |
| ------------------------------- | ------------------------------------------------------------ |
| `RiskSearchStrategy`            | `aggregate(応手の評価の列)` で1つの評価を返す抽象クラスです。応手が無いときは `nullopt` です。 |
| `WorstCaseStrategy`             | 最小値を返します。`name()` は `worst_case` です。                         |
| `CvarStrategy(alpha)`           | 悪い側の割合 alpha（0 より大きく 1 以下）の平均を返します。`name()` は `cvar` です。     |
| `select_safest(戦略, 候補手ごとの応手評価)` | 各候補手を集約し、最も良い候補手の添字を返します。                                    |

## 規則

- CVaR の件数は、応手の数に alpha を掛けて切り上げた数です。少なくとも 1 件を使います。
- 応手の評価は有限値でなければなりません。非有限の値は `invalid_argument` です。
- `select_safest` は応手が無い候補手を除きます。同点は先の候補手を残します。使える候補が無ければ `nullopt` です。
- 処理は純粋な計算です。乱数を使わないため、同じ入力なら同じ結果になります。

## BadMoveEvaluator との接続（v1 実装済み）

`BadMoveEvaluator` の出力は「高いほど危険」（badness ∈ [0, 1]）で、`RiskSearchStrategy` は「高いほど良い」効用を集約します。両者の向きを揃えるため、adapter を次の規則で定めます。

1. 効用: 候補手 m の応手 r の効用は `u(r) = -(駒損)` です。駒損は `badness × full_loss_value` で求めます。`full_loss_value` は `BadMoveEvaluator` の既定値 10（飛車相当）です。この 10 は仮の値（#54）です（根拠は #54 本文に無く、実測後に定めます）。新しい定数は増やしません。
2. 効用の列: v1 の `BadMoveEvaluator` は相手の最大の駒損を既に 1 つに集約しています。したがって候補手 m の効用の列は長さ 1 の `[-badness(m) × full_loss_value]` です。
3. 集約: `WorstCaseStrategy` または `CvarStrategy` で `agg(m)` を求めます。長さ 1 のときは両者とも `agg(m) = u` です。
4. 符号反転と正規化: `risk(m) = clamp(-agg(m) / full_loss_value, 0, 1)` です。効用は常に 0 以下なので、`risk` は `badness` と一致します。
5. 出力: `BadMoveScore.risk` に `risk(m)` を入れます。`confidence` と `badness` は `BadMoveEvaluator` の値をそのまま使います。

### 規則

- `full_loss_value` が 0 以下、または有限でない場合は `invalid_argument` です。
- 入力の `badness` が `[0, 1]` の外、または有限でない場合は `invalid_argument` です。
- 候補手ごとの出力は入力と同じ順序で、件数も一致させます。
- 同じ入力なら同じ結果になります。乱数を使いません。

### 既定値と退けた案

- 既定値: `full_loss_value` は `BadMoveEvaluator` の既定 10 を使います（仮の値（#54））。新しい定数は作りません。CVaR の `alpha` には既定値を置かず、呼び出し側が指定します。
- 退けた案: 効用を符号反転して `badness` と混ぜる案は、向きの取り違えを隠すため退けました。符号反転は adapter で明示的に行います。
- 退けた案: `risk` を固定重みで `badness` や `collapse` と加算する案は、重みの根拠がないため退けました。v1 では加算しません。
- 退けた案: 平均だけで候補手を選ぶ案は、崩れる応手を見落とすため退けました。本Issueの目的（最悪リスクを抑える）に反します。

### 未実装（依存先）

- 閾値（危険とみなす `risk` の境界、CVaR の `alpha` の推奨値）の実測による定義。依存先: 対局評価。実測前に値を決めません。（#54）
- 学習による危険度の推定。依存先: 学習基盤。（#54）
- 採用条件（同一条件の未学習評価で固有目的が改善すること）の判定。依存先: 対局評価。（#54）

### 対象外（後続Issue）

- 応手の生成と多段の探索木（相手の応手ごとの評価列）。v1 では長さ 1 の列だけを扱います。
- `RiskSearchStrategy` を探索器へ組み込むこと。
- 「相手の応手の数が 2 以上の列」で CVaR の差が出ることの実測。（#54）

### 検査（追加分）

- 長さ 1 の列で、worst-case と CVaR が `badness × full_loss_value` と一致すること。
- `risk` が `[0, 1]` に収まり、`badness` と一致すること。
- `full_loss_value` と `badness` の不正値が拒否されること。

## 検査

`kadoka_risk_search_strategy_test`（CTest 登録）で次を確かめます。

- 最悪ケースが最小値を返すこと、応手が無いと `nullopt` になること。
- CVaR が悪い側の割合の平均を返すこと。alpha = 1 が全体の平均になること。少なくとも 1 件を使うこと。
- 最悪ケース ≤ CVaR ≤ 平均 が成り立つこと。
- 平均が高くても最悪の評価が悪い手より、安定した手が最悪ケースで選ばれること。
- 不正な alpha と非有限の評価が拒否されること。
