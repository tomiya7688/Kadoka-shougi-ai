# シーソー v1

- 目的: Issue #369 のシーソー（盤面の左右対称性を追求する公式AI）の仕様と、完了条件ごとの達成状況を定めます。
- 状態: v1 実装（一部未達あり。達成状況は後述）
- 最終確認日: 2026-12-25

## 要約

シーソーは、盤面の左右対称性を数値化し、合法手のうち手後の対称性が最も高くなる手を選ぶ参照AIです。左右の鏡映（筋だけを 10-f へ写す）を基準にし、駒種・所有者・駒種の抽象化した形・利き・可動手数の5成分を重み付き平均で合成します。着手の価値は手後の合成値で、手前からの改善量を RepairGain として記録します。相手が対称性を崩す手（anti-symmetry exploiter）との対局、mirror-match、ベンチマーク、#323 向けの overlay JSON を備えます。勝率は目的に含めません。

未達は、相手の崩し方の戦術探索、League GUI での描画、Rating によるベンチマークの3点です。理由は「完了条件の達成状況」に書きます。

## 目的と非目標

- 目的: 盤面の左右対称性を高く保つ、または取り戻す手を選ぶこと（Issue #369 の Core）。
- 非目標: 勝率の最大化。対称性を優先した結果、将棋として不利な手を選ぶことは仕様上許容します。
- 公式個体の識別: 競技個体は `kadoka/best/participant_registry.hpp` の Registry に登録します（family `seesaw`、layer `raw`、kind `classical`）。

## 左右鏡映（LR MirrorTransform）

`mirror_square` は筋 f を 10-f へ写し、段は変えません。`mirror_lr` は各段の9マスを反転し、駒の所有者・成り・持駒・手番を保持します。`mirror_lr(mirror_lr(p)) == p` を満たします。5筋は自分に対応するため、中央の手は左右差を増やしにくくなります。

## 成分と合成値

| 成分        | 内容                          | 重み（既定） |
| --------- | --------------------------- | ------ |
| piece     | 左右の対応マスで駒種と手番が一致する割合        | 1.0    |
| ownership | 所有者（手番）が一致する割合              | 1.0    |
| shape     | 成り・馬・龍を元の駒へ戻して所有者と比べた一致の割合  | 1.0    |
| control   | 両色の利きの有無が左右で一致する割合（81マス×2色） | 1.0    |
| mobility  | 両色の筋ごとの可動手数の左右の釣り合い         | 1.0    |

合成値 `total` は重みの正規化平均で、[0,1] に収まります。重みは `validate_symmetry_weights` が負・NaN・Inf・全ゼロを拒否します。持駒は piece と ownership の成分には含めず、材料の比較（生存条件）で使います。

## RepairGain と残存非対称度

- `repair_gain(before, after)` は `after.total - before.total` です。負なら悪化です。
- `residual_asymmetry` は `1 - total` です。

## 着手選択

- 1手（`depth = 1`）: 合法手ごとに手後の合成値を求め、最大の手を選びます。同点は生成順で先の手です。
- 2手（`depth = 2`）: 相手の応手の合成値を `Expected`（平均）または `WorstCase`（最小）で集約し、`discount` で割り引きます。
- preset: `PureSymmetry`（対称度の最大化のみ）、`SymmetryWithSurvival`（相手の応手後に自分の材料が `survival_loss_limit` を超えて減る手を除外。無ければ全候補から選び `survival_fallback` を立てる）、`SymmetryNearEqual`（最良から `near_equal_epsilon` 以内の手のうち自分の材料が多い手）。

既定値は `SeesawPolicyConfig` の初期値です。すべて設定化しており、値の範囲は `validate_seesaw_config` が検査します。

## 相手の崩し方（anti-symmetry exploiter）

`select_anti_symmetry_move` は、相手の立場で手後の合成値を最も下げる合法手を選びます。`classify_exploit_tactic` は、その手を次の観測ラベルへ分類します（Check > Promotion > Capture > Drop > OneWing > Quiet の順）。

| ラベル       | 意味                              |
| --------- | ------------------------------- |
| check     | 王手                              |
| promotion | 成り                              |
| capture   | 駒を取る                            |
| drop      | 持駒を打つ                           |
| one_wing  | 1・2・3筋または7・8・9筋への手（上のどれにも当たらない） |
| quiet     | 上のどれにも当たらない手                    |

## 対局実験とベンチマーク

- `play_seesaw_match`: 両側を同じ（または別の）設定で指す mirror-match です。軌跡（`MatchTrace`）に各手後の合成値、RepairGain、USI、中央（5筋）の手数、分類ラベルを記録します。同じ入力では同じ軌跡になります。
- `play_exploiter_match`: シーソーと exploiter の対局です。
- `run_seesaw_benchmark`: 複数局面で exploiter 対局を行い、軌跡を `aggregate_seesaw_traces` へ渡します。
- `aggregate_seesaw_traces`: 対局に依存しない純粋な集計です。軌跡の列から次の指標を求めます。平均合成値、崩し直後の RepairGain の平均、残存非対称度の平均、中央の手の割合、回復手数の平均、相手の手の強制性（王手・成り・取る手の割合）、手の多様性（全手の USI のうち異なるものの割合）。軌跡の配列長が手数と合わない場合は invalid_argument になります。

## overlay（#323 向け）

`build_symmetry_overlay_json` は、81マスの左右対応（`mirror_file` と一致フラグ）、各成分、RepairGain、残存非対称度、選んだ手、一般AIの最善手の有無を JSON 文字列にします。描画そのものは #323 の League GUI の担当です。

## Pure/Reference の登録

`seesaw_references()` は次の6件を登録表とします（ID は重複しません）。

- `pure_lr_piece_symmetry_v1`、`pure_lr_shape_symmetry_v1`、`pure_lr_control_symmetry_v1`
- `pure_composite_symmetry_v1`、`pure_symmetry_repair_v1`、`pure_symmetry_trajectory_v1`

`register_seesaw_references` は、各個体を `kadoka::best::ParticipantRegistry` へ登録します。探索設定の hash は、重み・preset・深さ・集約・割引・閾値の文字列から作ります。オーケストレーターと時間制御は使わないため、`none` の固定 map を hash の入力にします。同じ個体の再登録は Registry が `invalid_argument` で拒否します。

## 完了条件の達成状況（Issue #369）

| No. | 完了条件                           | 状態        | 根拠                                                                                                     |
| --- | ------------------------------ | --------- | ------------------------------------------------------------------------------------------------------ |
| 1   | LR MirrorTransform             | 達成        | `mirror_square`・`mirror_lr`。`mirror_lr` の2回適用の一致を試験                                                    |
| 2   | ownership-aware piece symmetry | 達成        | `piece`・`ownership` 成分。試験あり                                                                            |
| 3   | shape symmetry                 | 達成        | `shape` 成分（成り・馬・龍を抽象化）                                                                                 |
| 4   | control/mobility symmetry      | 達成        | `control`（利きマップ）・`mobility`（筋別可動手数）成分                                                                  |
| 5   | composite normalization        | 達成        | 重みの正規化平均。`validate_symmetry_weights` で不正値を拒否                                                           |
| 6   | RepairGain                     | 達成        | `repair_gain`・残存非対称度。軌跡に記録                                                                             |
| 7   | 1-ply selector                 | 達成        | `select_seesaw_move`（depth = 1）。同点の扱いを試験                                                               |
| 8   | multi-ply symmetry search      | 達成（深さ2まで） | depth = 2、`Expected`・`WorstCase`、割引。3手以上は仕様外                                                           |
| 9   | anti-symmetry exploiter        | 部分        | 合成値を最も下げる1手の選択と戦術ラベルの記録は達成。one-wing 攻撃・犠牲・強制王手列の探索は未実装（後述）                                             |
| 10  | Pure/Reference registration    | 達成        | 6件の登録表と `ParticipantRegistry` への登録。重複拒否を試験                                                             |
| 11  | #323 overlay                   | 部分        | overlay JSON（81マス・成分・RepairGain・選んだ手）は達成。描画は #323 の League GUI が未実装のため未達                               |
| 12  | benchmark                      | 部分        | 対称性・RepairGain・残存非対称度・中央の手・回復手数・強制性・多様性の集計（`aggregate_seesaw_traces`、固定軌跡で試験）は達成。Rating と anti-exploiter の他AIとの対局成績は、League 対局の実行基盤が必要なため未実装 |
| 13  | mirror-match experiment        | 達成        | `play_seesaw_match`。同じ入力で同じ軌跡になることを試験                                                                  |

### 部分・未達の理由

- 9: 現在の exploiter は1手先の最小化です。犠牲や強制王手の列を読む探索は、探索器（#217 の Core 探索）の上に別途設計が必要です。戦術ラベルで観測できる範囲に留めています。
- 11: overlay のデータ契約までを本 Issue の範囲とします。描画は #323 の仕様と GUI 実装に従います。
- 12: Rating とシーソー対他AIの成績は、League の対局結果と Rating 保存（#323 系・`kadoka/league`）を前提にします。本 Issue の対局実験は、その入力を作るための軌跡を出します。

## 仕様不足（#369）

未達の3件（9・11・12）は、次の依存先の仕様が未確定のため実装していません。推測で仮の値を入れることは避けています。

- 9（多手の対称性探索と exploiter の強制列）: 相手の応手列（犠牲・強制王手・one-wing 攻撃の連続）を読む探索が必要です。必要な仕様は、探索の深さ・枝刈り・打ち切り条件を #217 の Core 探索が提供する形です。#217 の探索 API が確定するまで、本節の depth = 2 を超える探索は仕様外とします。
- 11（League GUI への overlay 描画）: 描画の仕様は #323 が定めます。`ui/` に League 画面の実装は見当たらず（確認時点の `ui/` は preset 系のみ）、overlay JSON のデータ契約までを本 Issue の範囲とします。
- 12（Rating によるベンチマークと anti-exploiter の他AIとの成績）: 集計部分（固定軌跡からの指標計算）は完了し、依存しない部分は実装済みです。残りは `RatingStore`（`tools/ai_league`）への入力です。対局結果を集めて渡す経路（対局結果 Store と Scheduler の接続）が未実装のため、Rating の列は未実装です。必要な仕様は、シーソーの対局結果を `RatingStore` の更新入力へ変換する規則と、比較対象の対局数・時間予算です。対局数の既定値は、この仕様が定まるまで定めません。

## 検証

- `kadoka_seesaw_test`（CTest 名 `kadoka_seesaw_test`）: 左右鏡映、成分、RepairGain、1手・2手の選択、preset、exploiter、Objective、登録表、登録の重複拒否、戦術分類、mirror-match、ベンチマーク、固定軌跡からの集計（件数・割合・平均・回復手数・長さ不一致の拒否）、overlay を検査します。
- 検査: `python3 tools/check_json_comments.py --files <変更したC++>` で JSON 風コメントを検査します。

## 関連

- [PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)
- [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)
- [Pure Tree v1](tree/PURE_TREE_V1.md)
