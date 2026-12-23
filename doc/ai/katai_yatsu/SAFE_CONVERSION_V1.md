# かたいやつ用 相手のミス検出と Safe Conversion 状態機械（v1）

- 目的: 公式AI「かたいやつ」が、安全性を保ったまま相手のミスから勝ちを回収するための状態遷移（SURVIVE / PRESSURE / CONVERT）と、相手のミス検出器の交換可能なI/Fを定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）。Full Engine（#200）への接続、学習型の検出器、閾値の実測は後続です。
- 最終確認日: 2026-12-23
- 親ページ: [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- 関連Issue: #380（親 #200）。counterfactual regret の算出は #298 の後続です。
- 承認: 未承認（主担当の判断待ち）

> **この文書は日本語正本（canonical document）です。**

## 要約

「かたいやつ」は通常は「負けない」を最優先します。相手のミスが確認回数だけ連続して検出され、安全な勝ち筋が確立したときに限り、安全性を保ったまま CONVERT へ進みます。危険の上限を超えた手は、どの状態からでも SURVIVE へ戻します。状態機械は局面の計算を持たず、呼び出し側が与えた信号（危険度・安全マージン・相手の後悔・勝ち筋の信頼度）だけで決定的に遷移します。

## 状態

| 状態       | 意味                           |
| -------- | ---------------------------- |
| SURVIVE  | 通常状態。危険の最小化を優先し、無理に勝負しない     |
| PRESSURE | 相手のミスを確認したが、勝ち筋が未確定の状態       |
| CONVERT  | 安全な勝ち筋が確立した状態。長引かせることを価値にしない |

## 観測（Observation）

1手ごとに次の信号を与えます。すべて呼び出し側が算出します。

| 項目                          | 値域       | 意味                                  |
| --------------------------- | -------- | ----------------------------------- |
| `catastrophic_risk`         | [0, 1]   | 壊滅的な危険度。上限 `risk_limit` を超えると安全側へ戻す |
| `safety_margin`             | [0, 1]   | 安全マージン。高いほど安全                       |
| `opponent_regret`           | 0 以上の有限値 | 相手の直前の手の後悔（最善応手との差）                 |
| `conversion_confidence`     | [0, 1]   | 勝ち筋の信頼度                             |
| `winning_route_established` | bool     | 強制勝ち・詰み・安定した大優勢などの勝ち筋が確立したか         |

## 相手のミス検出器（I/F）

- `OpponentMistakeDetector::is_mistake(observation)` は、1手の観測から相手のミスかを真偽で返す交換可能な抽象です。状態を持ちません。
- 既定の実装は `RegretThresholdDetector` です。`opponent_regret` が閾値以上ならミスとみなします。
- 将来、物質損・玉の安全度低下・複数評価器の不一致などを組み合わせる検出器は、この I/F を実装して差し替えます（後続）。

## 遷移規則

確認回数 `confirm_plies` と静穏回数 `release_plies` は連続回数で数えます。単発の信号では遷移しないため、一時的な評価ノイズによる誤った攻めを防ぎます（hysteresis / confirmation）。

1. **危険超過（全状態共通）**: `catastrophic_risk > risk_limit` の手は、理由 `danger_rollback`（退避理由 `risk_limit_exceeded`）で SURVIVE へ戻します。PRESSURE や CONVERT に留まりません。#380 の既定の安全側の動作です。
1. **SURVIVE**: ミスが `confirm_plies` 手連続したら PRESSURE へ進みます（理由 `mistake_confirmed`）。
1. **PRESSURE**: 転換条件が `confirm_plies` 手連続したら CONVERT へ進みます（理由 `conversion_confirmed`）。ミスが `release_plies` 手連続で無ければ SURVIVE へ戻します（理由 `mistake_released`）。
1. **CONVERT**: 転換条件が1手でも崩れたら、確認を待たずに PRESSURE へ戻します（理由 `conversion_criteria_lost`）。再び CONVERT へ進むには、確認回数の連続が必要です。

転換条件は次の3つを同時に満たすことです。

- `safety_margin >= min_safety_margin`
- `conversion_confidence >= min_conversion_confidence`
- `winning_route_established` が真

許される遷移は、SURVIVE から PRESSURE、PRESSURE から CONVERT、PRESSURE から SURVIVE、CONVERT から PRESSURE、任意から SURVIVE（危険超過）だけです。SURVIVE から CONVERT への直接の遷移はありません。

## 既定の閾値（仮の値）

`deterministic_profile()` は次の仮の値を返します。閾値は実測後に定義するため、いずれも Issue #380 に紐づく仮の値です。

| 項目                          | 仮の値  |
| --------------------------- | ---- |
| `risk_limit`                | 0.05 |
| `min_safety_margin`         | 0.2  |
| `min_conversion_confidence` | 0.8  |
| `confirm_plies`             | 3    |
| `release_plies`             | 2    |

検出器の後悔閾値も仮の値です（テストでは 0.3 を使います）。

## Telemetry

各手について次を記録します。

- `mode`（この手の後のモード）と `previous_mode`（この手の前のモード）
- `reason`（遷移理由）と `fallback`（進めなかった理由、または安全側へ戻した理由）
- `safety_margin`、`opponent_regret`、`conversion_confidence`
- `mistake_detected`（検出器の判定）

名前は `mode_name`、`reason_name`、`fallback_name` で文字列にします。

## 安全不変条件

- 危険度が上限を超えた手の後は、必ず SURVIVE になります。
- CONVERT は、危険度が上限以下で、かつ転換条件を満たす手が続いたときだけ保たれます。
- 同じ観測の列には同じ記録を返します（決定的。乱数を使いません）。

これらはテストで、疑似的な観測列（5000手、固定の線形合同法）を流して確かめます。

## 非対象（後続）

- Full Engine（#200）への接続と、かたいやつの対局への組み込み。
- BadMoveEvaluator（#198）・Score Fusion（#199）・Risk Search からの信号の算出。現在は呼び出し側が数値を与えます。
- counterfactual regret の算出（#298）。
- 学習型の検出器と閾値の実測による確定。
- つめるやつ（攻撃特化AI）との統合。この状態機械は「かたいやつ」自身の勝ち切り機構であり、攻撃の目的関数やモデルは持ちません。

## テスト

`tests/safe_conversion_test.cpp`（CTest: `kadoka_safe_conversion_test`）で次を検証します。

- 既定の設定の妥当性と、不正な設定の拒否。
- 検出器の閾値の境界と、不正な閾値の拒否。
- 単発のミスでは遷移せず、連続で PRESSURE、さらに連続で CONVERT へ進むこと。
- CONVERT から条件喪失で PRESSURE へ戻り、危険超過で SURVIVE へ戻ること。
- 静穏な手数で PRESSURE から SURVIVE へ戻ること。
- 疑似的な観測列での安全不変条件と、許された遷移だけが起きること。
- 同じ入力で同じ記録を返すこと、reset で初期状態へ戻ること。
- 不正な観測（NaN など）と null の検出器を拒否し、状態を変えないこと。

## 関連

- [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- [危険度を重視する探索戦略（最悪ケース・CVaR）（v1）](../../training/RISK_SEARCH_STRATEGY_V1.md)
- [Score Fusion v1](../../training/SCORE_FUSION_V1.md)
