# 流砂の番人（#372）FlowMeter v1

- 目的: 採用された着手の履歴から「流れ」の値を逐次作る FlowMeterV0 の仕様と係数の扱いを定義します。
- 状態: v1 仕様（実装済み。係数は仮の値で、実測による調整は後続）
- 承認: 主担当（2026-12-23、差分と検査を確認）
- 最終確認日: 2026-12-23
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
