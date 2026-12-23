# 灯火（忘却 view）v1 仕様

- 目的: 局面情報を意図的に忘却した複数の view を決定的に作り、判断の頑健性と情報への依存性を測る指標を定義します。
- 状態: v1 仕様（純粋関数部分を実装済み、Engine・GUI・記録は未実装）
- 最終確認日: 2026-12-23

## 要約

忘却 view は、正本の局面（合法手生成・局面遷移に使う canonical core）はそのままにして、評価器へ渡す観測の一部だけを隠した view です。同じ局面と設定からは同じ MaskSet が作られ、候補手は同じ MaskSet の中で比べます。各 view での候補順位と評価値から、忘却への不変性（Invariance）、崩れやすさ（CollapseSensitivity）、忘却 view の合意（ForgottenConsensus）を求めます。最終スコアへの補正は上限つきで、基礎評価値との二重計上を抑えます。

本書は Issue #392 の完了条件のうち、局面や Engine に依存しない部分（mask の型、NeverForget 契約、MaskSet の決定的生成、各指標）の仕様を定めます。

## 対象範囲

- 実装済み: `kadoka::forget_view` の純粋関数と値の型（`tools/forget_view`、テスト `forget_view_test`）。
- 未実装: 評価器へ mask を適用する MaskedEvaluatorView、Engine 化、TurnContext 共有、telemetry、GUI、dataset・shortcut 診断モード。理由は「未実装の範囲」を参照してください。

## 観測区分と NeverForget

忘却の対象は `StateField` で表す観測区分です。区分は次の2群に分けます。

| 群 | 区分 | 扱い |
| --- | --- | --- |
| rule-critical | CanonicalBoard・Hands・SideToMove・PromotionState・RepetitionState・LegalMoveValidation・ClockContract | 忘却できない。mask に指定すると `RuleCriticalField` で拒否する |
| maskable | BoardRegion・PieceValueFeature・MaterialFeature・ControlFeature・MobilityFeature・KingSafetyFeature・HistoryContext・OpeningKnowledge・RetrievalMemory・SearchEvidenceDetail | 評価器向けの観測としてのみ忘却できる |

「忘れたから二歩を指した」を防ぐため、合法手生成と局面遷移は常に正本の局面を使います。忘却は評価器へ渡す観測にだけ作用させます。ルールの忘却は #318 の領域で、本書の対象外です。

## 忘却の種類

`ForgetType` は v0 の Forget Types に対応します。種類ごとに区分を1つ決め、`field_for` で求めます。

| 種類 | 区分 | target の意味 |
| --- | --- | --- |
| Region | BoardRegion | 盤面領域の番号（0 以上 region_count 未満） |
| History | HistoryContext | 切る手数（history_cut_plies） |
| PieceValue | PieceValueFeature | 0 |
| MaterialFeature・Control・Mobility・KingSafetyFeature | 各 feature 群 | 0 |
| OpeningKnowledge・RetrievalMemory・SearchEvidenceDetail | 同名の区分 | 0 |

`InformationMask` は種類・区分・target・severity（(0, 1] の有限値）・seed を持ちます。`validate_mask` は NeverForget 違反、種類と区分の不一致、severity の範囲外を検査し、`MaskCheck` で結果を返します。

## MaskSet の決定的生成

`generate_mask_set(position_key, config, seed)` は次の規則で MaskSet を作ります。

1. `validate_config` で設定を検査する。`max_views` は 1 以上、`severity_cap` は (0, 1]、`enabled_types` は空でない、`history_cut_plies` と `region_count` は 1 以上とする。
2. `views[0]` は忘却のない full view とする。
3. 残りの `max_views - 1` 個の view に、`enabled_types` から 1 つずつ mask を割り当てる（v0 の予算: views ≤ 8、1 view に主要な忘却 1 つ）。
4. 種類の選択と seed は、`position_key`・`hash_forget_config(config)`・`seed`・`kMaskSetVersion`・view 番号から splitmix64 系の混合で求める。乱数の状態は持たない。

同じ `(position_key, config, seed)` からは同じ MaskSet が作られます。候補手は入力に含まれず、同一 turn の候補は同じ MaskSet で比べます。`ForgetConfig` の既定の `enabled_types` は Region・MaterialFeature・Control・Mobility・KingSafetyFeature・History・SearchEvidenceDetail・OpeningKnowledge・RetrievalMemory です。

## 指標

`ViewScores` は行が view、列が候補手の評価値です。`scores[0]` が full view、以降が忘却 view です。評価値は有限値で、単位は呼び出し側が決めます。順位は競技順位（1 始まり、同点は同順位、次の順位は飛ばす）で求めます。

| 指標 | 定義 | 値の範囲 |
| --- | --- | --- |
| Invariance(a) | 忘却 view ごとの |順位 − full の順位| の平均を、(候補数 − 1) で割り、1 から引く | [0, 1]。1 は順位が保たれる |
| CollapseSensitivity(view) | 全候補の |順位の差| の合計を floor(候補数² / 2) で割る | [0, 1]。大きいほどその情報への依存が強い |
| ForgottenConsensus(a) | 忘却 view のうち、a が 1 位（同点を含む）の割合 | [0, 1] |
| RobustForgetScore(a) | 忘却 view の評価値の平均 − λ × 母分散 + μ × ForgottenConsensus(a) | 制限なし |
| FinalScore(a) | BaseScore(a) + bounded_weight × clamp(RobustForgetScore(a), −1, 1) | BaseScore ± bounded_weight |

忘却 view が無いとき、Invariance は 1、Sensitivity と ForgottenConsensus は 0 とし、RobustForgetScore は full view の値を平均とします。Invariance は一致を正しさの証明にしません。全情報の基礎評価（BaseScore）と併せて読みます。

## 仮の値（Issue #392）

以下は仮の値です。実測の後に定義を直します。

- `max_views` = 8、`severity_cap` = 0.5、`history_cut_plies` = 8、`region_count` = 9
- `RobustConfig`: λ = 0.5、μ = 0.25、`bounded_weight` = 0.1

## 未実装の範囲と前提

次の項目は本書の純粋関数に依存しないため、別の作業として残します。

- MaskedEvaluatorView（評価器へ mask を適用する処理）: 確認できた範囲では、main の静的評価は駒価値（MaterialEvaluator）だけで、control・mobility・king-safety の feature 群や、区分ごとに隠せる評価器の入力がありません。この前提が無いと、忘却ありの評価値は作れません。
- Engine 化・Registry 登録・TurnContext での MaskSet 共有（#378 の SpecialtyObjective への接続を含む）。
- 忘却なし対照の対局、telemetry、Pure/Reference、GUI（Memory Fade Viewer）、dataset・shortcut 診断モード。
- ForgetBudget の動的な変更と、Selective Amnesia（対局内の永続的な忘却）。v0 では毎 turn 正本から view を作るため対象外です。

## 関連

- [Pure Tree v1 永続形式](tree/PURE_TREE_V1.md)（同じく純粋関数で検査する形式の例）
- [リーグ多様性メトリクス](../specifications/LEAGUE_DIVERSITY_METRICS.md)（指標の検査の例）
