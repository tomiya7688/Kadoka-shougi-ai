# シーソー v1

- 目的: Issue #369 のシーソー（盤面の左右対称性を追求する公式AI）の仕様と、完了条件ごとの達成状況を定めます。
- 状態: v1 実装（接続待ちあり。達成状況は後述）
- 最終確認日: 2026-12-28

## 要約

シーソーは、盤面の左右対称性を数値化し、合法手のうち手後の対称性が最も高くなる手を選ぶ参照AIです。左右の鏡映（筋だけを 10-f へ写す）を基準にし、駒種・所有者・駒種の抽象化した形・利き・可動手数の5成分を重み付き平均で合成します。着手の価値は手後の合成値で、手前からの改善量を RepairGain として記録します。相手が対称性を崩す手（戦術別の anti-symmetry exploiter）との対局、相手AIを差し込める対局と Rating 反映、mirror-match、ベンチマーク、#323 向けの overlay JSON を備えます。勝率は目的に含めません。

残る接続は、League GUI での overlay の描画（#323）と、スタティックマシンとの対局（#360）の2点です。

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

`select_anti_symmetry_move` は、相手の立場で手後の合成値を最も下げる合法手を選びます（1手読み）。`select_anti_symmetry_lookahead_move` は、シーソーが次に取れる最善の応手後の合成値の最大を、相手が手ごとに見込み、その値を最も下げる合法手を選びます（2手読み）。シーソーが回復を狙う性質そのものを相手が利用できるかを測るための手です。対局実験への接続は、下の戦術の指定で行います。合法手が無ければ nullopt を返し、負の重みは `invalid_argument` で拒否します。

2手読みを含む戦術は、`select_exploiter_move` の `ExploiterStrategy` で選びます。`play_exploiter_match` と `run_seesaw_benchmark` の引数 `strategy` に渡せます。既定は従来と同じ `Greedy` なので、既存の結果は変わりません。

| 戦術            | 候補にする手                       |
| ------------- | ---------------------------- |
| Greedy        | 全合法手（1手読み）                   |
| Lookahead     | 全合法手（2手読み）                   |
| OneWing       | 自分の駒（玉以外）が多い片翼（1-3筋か7-9筋）への手 |
| Sacrifice     | 着手先の駒を取り返されると駒割が下がる手         |
| ForcedCapture | 手後の相手の合法手がすべて取りになる手          |
| KingOverload  | 相手玉から2マス以内への手                |
| Promotion     | 成る手                          |
| CheckSequence | どの応手にも次の王手がある王手。無ければ任意の王手    |

候補の中では手後の合成値が最小の手を選びます。候補が無い手番は `Greedy` へ退避し、`exploiter_fallbacks` に数えます。戦術の効果を成績から読む時は、この回数も併せて見ます。

戦術の定義は、次の案を比べて選びました。

- 採用: 条件で合法手を絞り、その中で対称性を最も崩す手を選ぶ方式です。戦術ごとの効果を分けて測れて、同じ入力で同じ結果になります。
- 不採用: 合成値に戦術の加点を足す方式です。加点の重みが未確定の値になり、戦術ごとの効果を分けられません。
- 不採用: Core 探索（#217）で長い手順を読む方式です。探索の予算と評価の設計が必要で、固定条件の比較が難しくなります。王手の連続は3手の有無の確認に留めます（仮の上限: #369）。

`classify_exploit_tactic` は、その手を次の観測ラベルへ分類します（Check > Promotion > Capture > Drop > OneWing > Quiet の順）。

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
- `play_opponent_match`: 相手の着手を返す `MoveProvider` を渡して対局します。ダイナミックマシン（#359）は試験で接続しています。非合法手は `invalid_argument` で拒否します。スタティックマシン（#360）は実装が無いため未接続です。
- `rate_seesaw_matches`: 開始局面ごとに先後を入れ替えて対局し、決着した局を `RatingStore`（Glicko）へ反映します。手数上限で終わった局は引き分けにせず、未決着として Rating へ反映しません。引き分けにすると、指し切っていない対局が Rating を中央へ寄せるためです。
- `run_seesaw_benchmark`: 複数局面で exploiter 対局を行い、次の指標を集計します。平均合成値、崩し直後の RepairGain の平均、残存非対称度の平均、中央の手の割合、回復手数の平均、相手の手の強制性（王手・成り・取る手の割合）、手の多様性（全手の USI のうち異なるものの割合）。exploiter に対する勝ち・負け・未決着と、戦術の退避回数も返します。

## overlay（#323 向け）

`build_symmetry_overlay_json` は、81マスの左右対応（`mirror_file` と一致フラグ）、各成分、RepairGain、残存非対称度、選んだ手、一般AIの最善手（無ければ null）を JSON 文字列にします。左右の heatmap 用に各マス対の `match` と `control_asymmetry`（利きの非対称度）を、左右の活動量として先後別の1-4筋と6-9筋の利き数（`attacked_squares`）を持ちます。`candidate_totals` は、選んだ手・一般最善手・最も非対称にする手の手後の合成値です。描画そのものは #323 の League GUI の担当です。

## Pure/Reference の登録

`seesaw_references()` は次の6件を登録表とします（ID は重複しません）。

- `pure_lr_piece_symmetry_v1`、`pure_lr_shape_symmetry_v1`、`pure_lr_control_symmetry_v1`
- `pure_composite_symmetry_v1`、`pure_symmetry_repair_v1`、`pure_symmetry_trajectory_v1`

`register_seesaw_references` は、各個体を `kadoka::best::ParticipantRegistry` へ登録します。探索設定の hash は、重み・preset・深さ・集約・割引・閾値の文字列から作ります。オーケストレーターと時間制御は使わないため、`none` の固定 map を hash の入力にします。同じ個体の再登録は Registry が `invalid_argument` で拒否します。

## 完了条件の達成状況（Issue #369）

| No. | 完了条件                           | 状態             | 根拠                                                                                             |
| --- | ------------------------------ | -------------- | ---------------------------------------------------------------------------------------------- |
| 1   | LR MirrorTransform             | 達成             | `mirror_square`・`mirror_lr`。`mirror_lr` の2回適用の一致を試験                                            |
| 2   | ownership-aware piece symmetry | 達成             | `piece`・`ownership` 成分。試験あり                                                                    |
| 3   | shape symmetry                 | 達成             | `shape` 成分（成り・馬・龍を抽象化）                                                                         |
| 4   | control/mobility symmetry      | 達成             | `control`（利きマップ）・`mobility`（筋別可動手数）成分                                                          |
| 5   | composite normalization        | 達成             | 重みの正規化平均。`validate_symmetry_weights` で不正値を拒否                                                   |
| 6   | RepairGain                     | 達成             | `repair_gain`・残存非対称度。軌跡に記録                                                                     |
| 7   | 1-ply selector                 | 達成             | `select_seesaw_move`（depth = 1）。同点の扱いを試験                                                       |
| 8   | multi-ply symmetry search      | 達成（深さ2まで）      | depth = 2、`Expected`・`WorstCase`、割引。3手以上は仕様外                                                   |
| 9   | anti-symmetry exploiter        | 達成             | 1手読み・2手読みと、片翼攻撃・犠牲・取りの強制・玉側への集中・成り・王手の連続の戦術別 exploiter。対局とベンチマークに接続し、試験あり                      |
| 10  | Pure/Reference registration    | 達成             | 6件の登録表と `ParticipantRegistry` への登録。重複拒否を試験                                                     |
| 11  | #323 overlay                   | 達成（描画は接続待ち）    | overlay JSON（81マスの heatmap・成分・RepairGain・候補手の比較）。描画は #323 の League GUI へ接続する部分で未接続             |
| 12  | benchmark                      | 達成（#360 は接続待ち） | 対称性・RepairGain・残存非対称度・中央の手・回復手数・強制性・多様性・exploiter 成績・Rating 反映。スタティックマシンとの対局は #360 へ接続する部分で未接続 |
| 13  | mirror-match experiment        | 達成             | `play_seesaw_match`。同じ入力で同じ軌跡になることを試験                                                          |

### 接続待ちの部分

- #323: overlay の描画は League GUI の担当です。本 Issue は JSON のデータ契約までを持ちます。
- #360: スタティックマシンは `MoveProvider` に渡すと対局と Rating 反映ができます。
- 実力の Rating 値は、固定条件の多数局を実行して得る値です。閾値は Issue の方針どおり実測後に定義します（仮の値は置きません: #369）。

## 検証

- `kadoka_seesaw_test`（CTest 名 `kadoka_seesaw_test`）: 左右鏡映、成分、RepairGain、1手・2手の選択、preset、exploiter、Objective、登録表、登録の重複拒否、戦術分類、mirror-match、ベンチマーク、overlay、戦術別 exploiter、相手AIとの対局と Rating 反映を検査します。
- 検査: `python3 tools/check_json_comments.py --files <変更したC++>` で JSON 風コメントを検査します。

## 関連

- [PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)
- [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)
- [Pure Tree v1](tree/PURE_TREE_V1.md)
