# 灯火（忘却 view）v1 仕様

- 目的: 局面情報を意図的に忘却した複数の view を決定的に作り、判断の頑健性と情報への依存性を測る指標を定義します。
- 状態: v1 仕様（忘却の適用・指標・診断の純粋関数を実装済み、Engine・Registry・対局・GUI・保存は未接続）
- 最終確認日: 2026-12-28

## 要約

忘却 view は、正本の局面（合法手生成・局面遷移に使う canonical core）はそのままにして、評価器へ渡す観測の一部だけを隠した view です。同じ局面と設定からは同じ MaskSet が作られ、候補手は同じ MaskSet の中で比べます。各 view での候補順位と評価値から、忘却への不変性（Invariance）、崩れやすさ（CollapseSensitivity）、忘却 view の合意（ForgottenConsensus）を求めます。最終スコアへの補正は上限つきで、基礎評価値との二重計上を抑えます。

本書は Issue #392 の完了条件のうち、局面や Engine に依存しない部分（mask の型、NeverForget 契約、MaskSet の決定的生成、各指標）の仕様を定めます。

## 対象範囲

- 実装済み: `kadoka::forget_view` の純粋関数と値の型（`tools/forget_view`、テスト `forget_view_test`）。
  - 追加分（#392）: 観測区分の可視性 `field_visible`、欠損を含む観測値 `observe_value`、ForgetBudget の判定 `within_budget`、Pure / Reference の参照名 `PureReference`・`pure_reference_name`。
  - 追加分（#392、既定値の反映）: 評価器へ渡す直前に駒価値を隠す `masked_evaluator_view`（MaskedEvaluatorView）、記録項目を作る `forget_telemetry`（ForgetTelemetry）、MaskSet の識別値 `mask_set_id`。
  - 追加分（#392、忘却の適用と診断）: Region・Feature・History・Search Detail の忘却の適用、turn 内の mask 共有 `score_with_shared_masks`、dataset・shortcut 診断 `diagnose_forgetting`。
- 設計のみ: GUI（Memory Fade Viewer）の表示仕様。実装は未着手。
- 未接続: Engine 化、Registry 登録、対局、SpecialtyObjective への接続、GUI の実装、診断記録の保存。理由は「依存先」を参照してください。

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

## 可視性と ForgetBudget

`field_visible(view, field)` は、評価器へ渡す観測で区分が見えるかを返します。rule-critical な区分は常に見えます。view の mask と区分が一致する場合だけ見えません。隠した区分は欠損であり、0 や空の値として扱いません。severity は可視性に使いません（部分的な隠し方は仕様不足のため未定義）。

`observe_value(view, field, value)` は、評価器の観測値を見える場合だけ返します。隠した区分は 0 ではなく欠損（`std::nullopt`）を返し、値は有限値に限ります（#392 の欠損規則）。評価器の観測ごとの適用は「忘却の適用」の節の関数で行います。

`within_budget(mask_set, config)` は MaskSet が v0 の予算に収まるかを返します。判定は次のとおりです。

- `config_hash` が設定の識別値と一致する。
- view 数が 1 以上 `max_views` 以下である。
- `views[0]` は mask を持たない full view である。
- 以降の view は mask を 1 つだけ持ち、`validate_mask` が Ok で、種類が `enabled_types` に含まれ、severity が `severity_cap` 以下である。

## Pure / Reference の参照名

Issue #392 の Pure / Reference 名は `PureReference` と `pure_reference_name` で表します。対応は次のとおりです。

| PureReference | 参照名 | 対応する関数・区分 |
| --- | --- | --- |
| RegionForgetting | pure_region_forgetting_v1 | `apply_region_forgetting` |
| FeatureForgetting | pure_feature_forgetting_v1 | `apply_feature_forgetting` |
| HistoryForgetting | pure_history_forgetting_v1 | `apply_history_forgetting` |
| SearchDetailForgetting | pure_search_detail_forgetting_v1 | `apply_search_detail_forgetting` |
| ForgottenConsensus | pure_forgotten_consensus_v1 | `forgotten_consensus` |
| ForgetInvariance | pure_forget_invariance_v1 | `invariance` |

## 評価器への適用と telemetry（既定値、#392）

Issue #392 の未決定項目を、次の既定値で決めます。どれも後から実測で直せるよう、関数と定数に分けています。

### 評価器の入力区分（決定）

- 評価器の入力区分は `kEvaluatorInputField` = `PieceValueFeature`（駒価値）の 1 つだけとします。main の静的評価は駒価値（MaterialEvaluator）だけを使い、control・mobility・king-safety の入力を持たないためです。
- 理由: 「駒価値」は `ForgetType::PieceValue` と `PieceValueFeature` の対応がそのまま当たります。
- 退けた案: `MaterialFeature` を評価器の入力にする案。v0 の Feature Forgetting の「material」の群として定義されており、駒価値の 1 区分と一致する保証がないため退けました。
- 仮の値（#392）。評価器の入力区分が増えたら版を上げて見直します。

### MaskedEvaluatorView（決定）

`masked_evaluator_view(view, material_value)` は、評価器へ渡す直前に駒価値だけを隠す純粋関数です。結果は `MaskedEvaluatorView`（`material` と `hidden_field_count`）です。

| view の状態 | 結果 |
| --- | --- |
| mask が無い | 観測値を見せる（`hidden_field_count` 0） |
| severity が 0 | 完全可視（見せる） |
| severity が (0, 1]、区分が `PieceValueFeature` | 区分を隠す。`material` は欠損（`std::nullopt`、0 ではない）。`hidden_field_count` 1 |
| severity が (0, 1]、区分が他 | 見せる（評価器の入力ではないため） |
| severity が [0, 1] の外、または有限でない / 観測値が有限でない | `std::invalid_argument` |

- severity 0 は完全可視、1 は欠損とします。0 と 1 の間の値の意味は未定義のため、0 より大きい値は全て隠す側に倒します（情報を残すより隠すことを安全側とします）。これは仮の値 #392 です。
- 退けた案: 0 と 1 の間を連続的な信頼度で表す案。評価器の出力の混ぜ方が未定義なため退けました。0.5 以下を見せる案も、既定の `severity_cap` が 0.5 のため、既定の mask が常に見えてしまうので退けました。
- `field_visible` の可視性（severity を使わない）は変えません。severity の扱いは評価器へ渡す層だけの規則です。

### telemetry（決定）

記録する項目は次の三つに限ります。

| 項目 | 内容 |
| --- | --- |
| `mask_set_id` | MaskSet の 64bit 識別値（version・position_key・config_hash・seed の混合） |
| `hidden_field_count` | その view で隠した評価器の入力区分の数（0 または 1） |
| `within_budget` | ForgetBudget（`within_budget`）の判定結果 |

- 理由: 忘却 view の再現（識別値）、どれだけ隠したか（隠した数）、予算に収まったか（判定）の三つで、評価の再現と予算の監査に足りるためです。
- 退けた案: 候補手ごとの評価値や局面そのものを記録する案。局面情報を残すことになり、忘却の目的に反するため退けました。また、候補ごとの値は指標の計算で別に扱うため、ここには含めません。
- 保存形式（ファイル形式・書き出し先）は未定義のため、この関数は値を返すだけで記録しません。

## 忘却の適用（#392）

どれも入力を変更せず、隠した情報は欠損にします。mask の区分が一致し、severity が 0 より大きい場合だけ隠します（仮の値 #392）。

| 関数 | 入力 | 規則 |
| --- | --- | --- |
| `apply_region_forgetting` | 81 マスの盤面観測 | 3x3 の 9 領域のうち target の領域を欠損にする |
| `apply_feature_forgetting` | material・control・mobility・king-safety | 対応する 1 群を欠損にする |
| `apply_history_forgetting` | 古い順の任意の履歴文脈 | 直近の target 手だけを残す（N 手以前を切る） |
| `apply_search_detail_forgetting` | 浅い要約と深い根拠 | 深い評価値と読み筋を捨て、要約を残す |

- 領域は 3x3 の 9 ブロックとします（仮の値 #392）。将棋の陣地（3 段ずつ）と左・中央・右の筋に沿い、Issue の表示例（左・右）と対応させやすいためです。段の帯だけに分ける案は左右を区別できないため退けました。`region_count` を 9 以外にした mask で 9 以上の target が出た場合は、適用時に拒否します。
- 履歴は指し手の識別子の列だけを受け取ります。千日手などの rule state は引数に含めないため、消えません。
- これらは観測の型を定める関数です。正本の局面からの観測の抽出は Engine 側の接続で行います（#217）。

## turn 内の mask 共有（#392）

turn で 1 回だけ MaskSet を作り、`score_with_shared_masks` で全候補を同じ view 列で評価します。評価は呼び出し口（`CandidateEvaluator`）で受け取るため、Engine に依存しません。候補ごとに MaskSet を受け渡す案は、別の mask が混ざる余地があるため退けました。

## dataset・shortcut 診断モード（#392）

`diagnose_forgetting` は着手を選ばない独立の Analyzer です。

| 項目 | 定義 |
| --- | --- |
| decision_stable | full view と同じ手を選ぶ（同点は番号の小さい候補） |
| value_stable | 全候補の評価値の差が許容値（0.05、仮の値 #392）以下 |
| policy_stable | 全候補の順位が full view と同じ |
| importance | 区分ごとの CollapseSensitivity の平均（CriticalInformation） |
| ShortcutRisk | 呼び出し側が不要と宣言した区分の importance。他の区分は欠損（判定しない） |

- どの feature が本来不要かは局面や目的で変わるため、呼び出し側の宣言を受け取ります。
- 退けた案: 他の区分より突出した sensitivity を自動で ShortcutRisk とする案。正当に重要な情報（玉の安全など）まで shortcut と判定するため退けました。
- 記録は値を返すだけです。ファイル形式と保存先は学習側の接続で決めます（#498）。

## GUI 設計（Memory Fade Viewer、設計のみ）

Issue #323 の表示仕様に従い、局面と忘却 view を並べて表示します。表示する内容は次のとおりです。

- 忘却した区分（盤面の領域と feature 群）
- view ごとの候補の順位の変化と評価値の変化
- ForgottenConsensus と CollapseSensitivity（区分ごと）
- Invariance の値
- ShortcutRisk と CriticalInformation（`diagnose_forgetting` の値。欠損の区分は「未判定」と表示します）

表示は AI の判断に使いません（AI core とは分離します）。

## 仮の値（Issue #392）

以下は仮の値です。実測の後に定義を直します（Issue #392）。

- `max_views` = 8、`severity_cap` = 0.5、`history_cut_plies` = 8、`region_count` = 9（Issue #392）
- `RobustConfig`: λ = 0.5、μ = 0.25、`bounded_weight` = 0.1（Issue #392）

## 仕様不足（#392）

次の点は Issue #392 の本文だけでは仕様が決まらないため、推測で作らず飛ばします。仕様が決まった時点で本節を更新します（Issue #392）。

- 部分的な隠し方（0 より大きく 1 未満の severity の意味）: 未定義です。既定では欠損として隠します（上記の決定を参照、#392）。
- telemetry の保存形式: 未定義です。項目は上記の三つに限り、保存は行いません（#392）。
- 既定の設定で駒価値が隠れない点: 既定の `enabled_types` に `PieceValue` を含めていないため、既定の MaskSet では評価器の駒価値は隠れません。含めるかは、対局での効果を測ってから決めます（本節では変えません、#392）。
- Selective Amnesia（対局内の永続的な忘却）と ForgetBudget の動的な変更: v0 では毎 turn 正本から view を作るため対象外です。v1 以降の仕様が無いため未定義です（#392）。
- Memory Decay（`memory_weight(t)` の age の単位と decay の値）: 未定義です（#392）。

## 依存先（#392）

次の項目は本書の純粋関数に依存しないか、依存先の仕様が未実装のため、別の作業として残します（#392）。

| 未実装の項目 | 依存先 | 理由 |
| --- | --- | --- |
| Engine 化・正本の局面からの観測の抽出 | #217（Core の履歴・合法手・終局判定、Engine の入出力） | 接続部分 |
| Registry 登録・対局・忘却なし対照の対局 | Engine 化の完了（#217） | Engine に依存する |
| ForgetObjective の SpecialtyObjective への接続 | #378 | 接続部分。候補の文脈から観測と評価口を作る側 |
| telemetry・診断記録の保存 | #498 | 保存先の契約との接続部分 |
| Pure/Reference の実測 | 対局・評価の実行 | 学習・対局は本作業では実行しない |
| GUI（Memory Fade Viewer）の実装 | #323 | 本 Issue の完了条件は表示の設計まで |

## 関連

- [Pure Tree v1 永続形式](tree/PURE_TREE_V1.md)（同じく純粋関数で検査する形式の例）
- [リーグ多様性メトリクス](../specifications/LEAGUE_DIVERSITY_METRICS.md)（指標の検査の例）
