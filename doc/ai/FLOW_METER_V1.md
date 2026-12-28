# 流砂の番人（#372）FlowMeter と流れの判断 v1

- 目的: 採用された着手の履歴から「流れ」を作り、着手選択へ反映する仕組みの仕様と係数の扱いを定義します。
- 状態: v1 仕様（実装済み。係数は仮の値で、実測による調整は後続）
- 承認: 主担当（2026-12-23、差分と検査を確認）
- 最終確認日: 2026-12-28
- 関連: [流砂の番人の Issue #372 の対応状況](../ai_catalog/ISSUES_428-357.md)、[逃げ恥 Courage ablation v1](FEAR_LAB_V1.md)

## 要約

対局中に確定した着手（と任意の評価値）だけから流れの値（[-1,1]）を作ります。追い風では強制力の高い手を好み、向かい風では交換と静かな手で流れを切ります。迷信の点数は盤面評価と分けて記録します。ON/OFF/shuffled/inverted の比較、参照実装、集計指標、Flow Meter 用の JSON も持ちます。係数と閾値はすべて仮の値（Issue #372）で、棋力は未実測です。未接続なのは他の Issue への接続口だけです。

## 対象と未接続

| 完了条件                                                  | 実装                                                                                  | 未接続の接続部分                                |
| --------------------------------------------------------- | ------------------------------------------------------------------------------------- | ----------------------------------------------- |
| FlowState contract・FlowMeter・TurningPointDetector       | `flow_decision`（`FlowState`・`FlowHistory`・`detect_turning_points`）と `flow_meter` | なし                                            |
| FlowCompatibility・Continuation・Reset・SuperstitionLayer | `select_flow_move`・`choose_flow_move`                                                | 探索の評価値を `board_value` に渡す部分（#217） |
| history-aware search state                                | `DecisionState`・`flow_trajectory_score`                                              | αβ探索の置換表キーへの組み込み（#217）          |
| ablation・benchmark                                       | `tools/flow_lab` の `run_ablation`・`game_metrics`・`turning_prediction`              | 対局を回して Rating を測る部分（#205・#323）    |
| Pure/Reference                                            | `pure_*_v1` の6件                                                                     | Registry への登録（#317）                       |
| #323 Flow Meter                                           | `flow_meter_json`（描画用データ）                                                     | GUI の描画（#323）                              |

既存の `FlowStateV0` と `FlowObjective` は、連続駒取りの参照実装として変更しません。

## 更新式

採用着手ごとに次の式で値を更新します。

```
value_t = clamp(alpha * value_{t-1} + sign(mover) * (capture_weight * capture + check_weight * check + promotion_weight * promotion), -1, 1)
```

- `capture`: 移動先に駒があるか。`check`: 指した後に相手の玉が王手を受けているか。`promotion`: 指し手が成りか。
- `sign(mover)`: 先手は +1、後手は -1。
- 寄与が 0 の手は減衰だけを行います。寄与があった手数は `last_event_ply` と `event_count` に記録します。

## 係数（仮の値）

| 係数             | 既定値 | 扱い                                          |
| ---------------- | ------ | --------------------------------------------- |
| alpha            | 0.8    | 仮の値（Issue #372 で調整する。範囲は [0,1]） |
| capture_weight   | 0.2    | 仮の値（Issue #372 で調整する。0 以上）       |
| check_weight     | 0.15   | 仮の値（Issue #372 で調整する。0 以上）       |
| promotion_weight | 0.1    | 仮の値（Issue #372 で調整する。0 以上）       |

係数の根拠は未実測です。リーグの対局結果から値を決めるときは、`FlowMeterParams` の値だけを差し替えます。

## 流れの判断の仕様

値の更新は FlowMeter の式に、評価変化 `eval_weight * eval_delta`（先手視点）を加えた形です。評価がなければ `FlowMeterV0` と同じ値になります。視点の側の値が `neutral_band` を超えれば追い風、下回れば向かい風です。

| 項目                             | 定義                                                                                                                                                      |
| -------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------- |
| confidence・initiative           | 直近 `window` 手の事象数（差）を `window` で割る                                                                                                          |
| persistence・volatility          | 同じ向きが続く手数・直近の平均変化量                                                                                                                      |
| comeback_pressure・collapse_risk | 直近の最小値からの回復量・最大値からの下落量                                                                                                              |
| 転換点                           | 向きの反転、または1手の変化が `surge` 以上。原因は blunder・king_escape・promotion・major_exchange・capture・attack・evaluation_reversal・fade の順に判定 |
| 適合度（追い風）                 | `強さ × (2 × min(1, 0.5王手 + 0.5駒取り + 0.25成り) - 1)`                                                                                                 |
| 適合度（向かい風）               | 駒取りは `+強さ`、駒取りでない王手と成りは `-強さ`、その他は0                                                                                             |
| 迷信                             | 3連続の事象、同じ駒種の連続活躍、直前の勝負手の成功、相手の2連続の後退。成立数 / 4                                                                        |
| 合計点                           | `board_value + lambda × 適合度 + mu × 迷信`。同点は先の候補                                                                                               |

停止理由は `selected`・`no_candidates`（終局）・`cancelled`・`budget` です。ablation は、Off が `lambda=mu=0`、Shuffled が seed で手の順を混ぜた記録、Inverted が相手視点の流れです。`superstition_cost` は `mu=0` の時との実現値の差です。実現値は集計だけに使い、選択には渡しません。

### 選んだ案と退けた案

- 履歴は手ごとの信号の記録で持ちます。値だけを持つ案は、shuffled 対照と転換点の再計算ができないため退けました。
- 犠牲の成否と攻めの失敗は原因に入れません。後の結果が必要で、未来を推論に入れない方針に反するためです。
- 適合度は式で決めます。学習で決める案は、教師にする実測がまだないため退けました。
- 向かい風の静かな手は0点にします。王手と成りを下げることで、攻めを控える方針は表せます。
- 時間の使い方と SESSION・OPPONENT の迷信 preset は対象外です。既定は現在の一局の流れです。

### 係数（仮の値・Issue #372）

`eval_weight` 0.25、`neutral_band` 0.05、`window` 8、`surge` 0.25、`blunder` 0.3、`torrent` 0.15、`lambda` 0.2、`mu` 0.05 です。いずれも `FlowParams` で差し替えられます。

## 検証

- `tests/specialty_test.cpp` の `test_flow_meter` と `test_flow_state_and_objective`。
- `tests/flow_lab_test.cpp`（CTest 名 `kadoka_flow_lab_test`）: 先後の反転、転換点、同一局面の異履歴、取消・予算・空候補・同点、ablation、参照実装との一致、指標、JSON。

## 変更履歴

- 2026-12-28: 流れの状態・転換点・適合度・迷信・ablation・参照実装・指標・Flow Meter データを追加。仕様不足の節は上の仕様に置き換え。
- 2026-12-25: 仕様不足の節を追加。
