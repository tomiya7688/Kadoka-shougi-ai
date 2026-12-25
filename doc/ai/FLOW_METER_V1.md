# 流砂の番人（#372）FlowMeter v1

- 目的: 採用された着手の履歴から「流れ」の値を逐次作る FlowMeterV0 の仕様と係数の扱いを定義します。
- 状態: v1 仕様（実装済み。係数は仮の値で、実測による調整は後続）
- 承認: 主担当（2026-12-23、差分と検査を確認）
- 最終確認日: 2026-12-25
- 関連: [流砂の番人の Issue #372 の対応状況](../ai_catalog/ISSUES_428-357.md)、[逃げ恥 Courage ablation v1](FEAR_LAB_V1.md)

## 要約

対局中に採用された着手だけから、先手視点の流れの値（[-1,1]）を更新します。値は `alpha` で直前の流れを減衰させ、手番側の符号で駒取り・王手・成りの寄与を加えます。盤面の評価値は使わず、未来の結果も入力にしません。係数は `FlowMeterParams` に1か所でまとめ、リーグの結果から差し替えられる入口にします。

## 対象と対象外

| 項目                                                                     | 扱い                        | 根拠                          |
| ---------------------------------------------------------------------- | ------------------------- | --------------------------- |
| FlowMeter（駒取り・王手・成りによる流れの値）                                            | 実装（V0）                    | Issue #372 の完了条件            |
| 評価変化・イニシアチブ・相手の悪手などの信号                                                 | 対象外（評価値の入力口が未定義）。後続単位     | #372 の候補信号のうち、盤面だけで決まるものに限る |
| FlowCompatibility・FlowContinuation・FlowReset                           | 対象外（探索への組み込み方を決めてから。後続単位） | Issue #372 の完了条件（未）         |
| SuperstitionLayer・ON/OFF/shuffled/inverted ablation・#323 GUI・benchmark | 対象外（後続単位）                 | Issue #372 の完了条件（未）         |
| 既存の FlowStateV0 と FlowObjective                                        | 変更しない（連続駒取りの参照実装として残す）    | 既存のテストを壊さないため               |

## 更新式

採用着手ごとに次の式で値を更新します。

```
value_t = clamp(alpha * value_{t-1} + sign(mover) * (capture_weight * capture + check_weight * check + promotion_weight * promotion), -1, 1)
```

- `capture`: 移動先に駒があるか。`check`: 指した後に相手の玉が王手を受けているか。`promotion`: 指し手が成りか。
- `sign(mover)`: 先手は +1、後手は -1。
- 寄与が 0 の手は減衰だけを行います。寄与があった手数は `last_event_ply` と `event_count` に記録します。

## 係数（仮の値）

| 係数               | 既定値  | 扱い                              |
| ---------------- | ---- | ------------------------------- |
| alpha            | 0.8  | 仮の値（Issue #372 で調整する。範囲は [0,1]） |
| capture_weight   | 0.2  | 仮の値（Issue #372 で調整する。0 以上）      |
| check_weight     | 0.15 | 仮の値（Issue #372 で調整する。0 以上）      |
| promotion_weight | 0.1  | 仮の値（Issue #372 で調整する。0 以上）      |

係数の根拠は未実測です。リーグの対局結果から値を決めるときは、`FlowMeterParams` の値だけを差し替えます。

## 検証

- `tests/specialty_test.cpp` の `test_flow_meter`: 係数の範囲外の拒否、駒取り・王手の符号、減衰、多数の駒取りでの範囲、対局開始時の初期化。
- 既存の FlowStateV0 の検証（`test_flow_state_and_objective`）は変更していません。

## 仕様不足（#372）

Issue #372 の未完了項目のうち、現時点の仕様だけでは実装できない項目を残します。推測の値や仮の式は置いていません。

| 完了条件 | 状態 | 不足している仕様 | 依存 |
| --- | --- | --- | --- |
| TurningPointDetector | 部分実装 | FlowStateV0 は `turning_ply` だけを持つ。Issue の `{ply, cause, before_flow, after_flow, magnitude}` の `cause` の分類と `magnitude` の定義が未定義 | 転換点の分類の仕様（#372 の設計深化） |
| FlowCompatibility | 未実装 | 候補手の点数化の式と、探索の点数へ加える重み（lambda）が未定義 | 探索への組み込み方（#217 の候補文脈と探索の仕様） |
| FlowContinuation | 未実装 | 追い風で選ぶ手の基準と閾値が未定義 | FlowCompatibility |
| FlowReset | 未実装 | 向かい風で選ぶ手の基準と閾値が未定義。FlowStateV0 の切れ判定は対象外 | FlowCompatibility |
| SuperstitionLayer | 未実装 | 迷信の信号の定義と重みが未定義。BoardValue と分けてログする形式が未定義 | 信号の定義（#372）と採用条件（#428） |
| history-aware search state | 対象外 | 探索の状態キー（DecisionState）への組み込みが未定義 | 探索仕様（#217） |
| ON/OFF/shuffled/inverted ablation | 未実装 | 対局の固定条件、shuffled の seed の決め方が未定義 | 対局ハーネス（#217 の Core adapter）、Registry（#317） |
| Pure/Reference | 未実装 | 参照実装の登録口が未定義 | #317 |
| #323 Flow Meter（GUI） | 未実装 | 表示項目の形式が未定義 | #323 |
| benchmark | 未実装 | 指標の閾値が未定義（#428 の採用条件は「実測後に定義」） | ablation の結果 |

依存: 上の表の「依存」列のとおりです。依存先が決まるまで、これらの項目は実装しません。

## 変更履歴

- 2026-12-25: 仕様不足の節を追加（#372 の未完了項目を依存と併記。コードは変更なし）。
