# シーソー v1

- 目的: Issue #369 のシーソー（盤面の左右対称性を追求する公式AI）の仕様と、完了条件ごとの達成状況を定めます。
- 状態: v1 実装（未接続の部分あり。達成状況は後述）
- 最終確認日: 2026-12-28

## 要約

シーソーは、盤面の左右対称性を数値化し、合法手のうち手後の対称性が最も高くなる手を選ぶ参照AIです。左右の鏡映（筋だけを 10-f へ写す）を基準にし、駒種・所有者・駒種の抽象化した形・利き・可動手数の5成分を重み付き平均で合成します。着手の価値は手後の合成値で、手前からの改善量を RepairGain として記録します。相手が対称性を崩す手（anti-symmetry exploiter）との対局、mirror-match、ベンチマーク、#323 向けの overlay JSON を備えます。勝率は目的に含めません。

相手の崩し方は戦術ごとの短い読みで扱い、左右の偏り（盤面の重心）も測ります。他のAIとの特別対局と相対 rating 差も測れます。未接続は、League GUI での描画（#323）、League 全体の Rating（#323 系の運用）、スタティックマシン（#360）との対局の3点です。理由は「完了条件の達成状況」に書きます。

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
- 3手（`depth = 3`、修復探索）: 応手ごとに自分が最も対称性を戻せる値を求め、2手の値と同じ方法で集約します。手後 t1、応手後 t2、修復後 t3 の評価値は `(t1 + d*t2 + d*d*t3) / (1 + d + d*d)`（d は `discount`）です。自分に指せる手が無い応手では t3 = t2 とします。修復後の値だけを使う案は、途中の崩れを無視するため退けました。4手以上は、合法手数の4乗の測定が必要になるため扱いません。
- preset: `PureSymmetry`（対称度の最大化のみ）、`SymmetryWithSurvival`（相手の応手後に自分の材料が `survival_loss_limit` を超えて減る手を除外。無ければ全候補から選び `survival_fallback` を立てる）、`SymmetryNearEqual`（最良から `near_equal_epsilon` 以内の手のうち自分の材料が多い手）。

既定値は `SeesawPolicyConfig` の初期値です。すべて設定化しており、値の範囲は `validate_seesaw_config` が検査します。

## 左右の偏り（均衡の崩れを測る量）

`measure_balance` は、盤上の玉を除く駒価値を色ごとに 1-4筋と 6-9筋へ分け、`(6-9筋 - 1-4筋) / 和` を偏りとします。`LeftRightImbalance` は2色の絶対値の平均、`BalanceAxis` は両色の駒価値で重み付けした平均の筋（5が中央）です。持駒は筋を持たないため含めません。軌跡、ベンチマーク（`average_left_right_imbalance`）、overlay の `balance` に出します。

左右の活動の釣り合いは、駒価値の偏りとは別に、可動手数の成分を手ごとに記録し、ベンチマークの `average_activity_balance`（1が釣り合い）にします。合成値の重みが可動手数を無効にする個体でも比較できます。

この量は観測専用で、着手選択の合成値には加えません。合成値へ加える案は、既存の参照個体の手と登録 hash の意味が変わるため退けました。色を区別せず合算する案は、自分の左の駒と相手の右の駒が打ち消し合うため退けました。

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

### 戦術別の探索

`select_exploit_move` は、`ExploiterConfig::strategy` に従って崩す手を選びます。`play_exploiter_match` と `run_seesaw_benchmark` の引数で指定でき、戦術ごとの成績を比較できます。既定の `Immediate` は `select_anti_symmetry_move` と同じです。

| 戦術                  | 候補の条件                                             |
| ------------------- | ------------------------------------------------- |
| Immediate           | 全合法手。手後の合成値が最小の手                                  |
| RepairDenial        | 全合法手                                              |
| OneWing             | 1-3筋か 7-9筋への手                                     |
| Sacrifice           | 中央以外で、取り返される升へ、取った駒より価値の高い駒を進める手                  |
| ForcedCapture       | シーソーの合法応手がすべて取る手になる手                              |
| KingSideOverload    | シーソーの玉から2升以内への手（距離2は仮の値、Issue #369）               |
| AsymmetricPromotion | 中央以外で成る手                                          |
| CheckSequence       | 王手。`check_depth`（1-3、既定2は仮の値、Issue #369）回まで王手を続ける |

`Immediate` 以外の評価値は、シーソーが最善の修復手を指した後の合成値です（小さいほど崩れます）。手後の値で評価する案は、すぐ取り返される手を過大に評価するため退けました。条件に当たる手が無ければ `Immediate` で代替し、`matched` を false にします。同点は生成順で先の手です。千日手は読みません（履歴は #217 の担当）。探索は合法手生成だけで完結するため、Core の探索器には依存しません。

## 対局実験とベンチマーク

- `play_seesaw_match`: 両側を同じ（または別の）設定で指す mirror-match です。軌跡（`MatchTrace`）に各手後の合成値、RepairGain、USI、中央（5筋）の手数、分類ラベルを記録します。同じ入力では同じ軌跡になります。
- `play_exploiter_match`: シーソーと exploiter の対局です。
- `run_seesaw_benchmark`: 複数局面で exploiter 対局を行い、次の指標を集計します。平均合成値、崩し直後の RepairGain の平均、残存非対称度の平均、中央の手の割合、回復手数の平均、相手の手の強制性（王手・成り・取る手の割合）、手の多様性（全手の USI のうち異なるものの割合）。

## overlay（#323 向け）

`build_symmetry_overlay_json` は、81マスの左右対応（`mirror_file` と一致フラグ）、各成分、RepairGain、残存非対称度、選んだ手、一般AIの最善手の有無を JSON 文字列にします。描画そのものは #323 の League GUI の担当です。

`candidates` は `most_symmetric`・`general_best`・`most_asymmetric` の手後の合成値、RepairGain、利き成分を比べます。手が無いか合法でない場合は null です。`pairs` の `black_control`・`white_control` は左右の升への利きの有無で、利きマップの非対称を示します。升の heatmap は `match` と利きの組から作ります。

## 特別対局と rating 差

`run_special_series` は、開始局面ごとにシーソーの先手と後手を1局ずつ指します。相手は `OpponentSelector`（局面から手を返す関数）です。`engine_opponent` で任意の `shogi::Engine`（ダイナミックマシン #359 など）を、`exploiter_opponent` で戦術別の exploiter を接続します。非合法手は拒否し、投了はシーソーの勝ちです。

rating 差は決着局だけから `400*log10(勝ち/負け)` で求めます。次の案は退けました。

- 手数上限の局を引き分けにする案は、差を0へ寄せるため退けました。`unfinished` として別に数えます。千日手などの履歴の判定は #217 の担当です。
- 全勝・全敗に補正値を足す案は、根拠の無い定数になるため退けました。差は無し（nullopt）とします。
- 絶対値の Rating をここで持つ案は、基準となる個体が League 側にあるため退けました。

## Pure/Reference の登録

`seesaw_references()` は次の6件を登録表とします（ID は重複しません）。

- `pure_lr_piece_symmetry_v1`、`pure_lr_shape_symmetry_v1`、`pure_lr_control_symmetry_v1`
- `pure_composite_symmetry_v1`、`pure_symmetry_repair_v1`、`pure_symmetry_trajectory_v1`

`register_seesaw_references` は、各個体を `kadoka::best::ParticipantRegistry` へ登録します。探索設定の hash は、重み・preset・深さ・集約・割引・閾値の文字列から作ります。オーケストレーターと時間制御は使わないため、`none` の固定 map を hash の入力にします。同じ個体の再登録は Registry が `invalid_argument` で拒否します。

## 完了条件の達成状況（Issue #369）

| No. | 完了条件                           | 状態         | 根拠                                                                              |
| --- | ------------------------------ | ---------- | ------------------------------------------------------------------------------- |
| 1   | LR MirrorTransform             | 達成         | `mirror_square`・`mirror_lr`。`mirror_lr` の2回適用の一致を試験                             |
| 2   | ownership-aware piece symmetry | 達成         | `piece`・`ownership` 成分。試験あり                                                     |
| 3   | shape symmetry                 | 達成         | `shape` 成分（成り・馬・龍を抽象化）                                                          |
| 4   | control/mobility symmetry      | 達成         | `control`（利きマップ）・`mobility`（筋別可動手数）成分                                           |
| 5   | composite normalization        | 達成         | 重みの正規化平均。`validate_symmetry_weights` で不正値を拒否                                    |
| 6   | RepairGain                     | 達成         | `repair_gain`・残存非対称度。軌跡に記録                                                      |
| 7   | 1-ply selector                 | 達成         | `select_seesaw_move`（depth = 1）。同点の扱いを試験                                        |
| 8   | multi-ply symmetry search      | 達成（深さ3まで）  | `Expected`・`WorstCase`・修復探索（depth = 3）、割引。4手以上は扱わない                                |
| 9   | anti-symmetry exploiter        | 達成         | 戦術別の8種の選択（one-wing・犠牲・強制取り・玉側集中・非対称成り・王手列）と戦術ラベル。試験あり                           |
| 10  | Pure/Reference registration    | 達成         | 6件の登録表と `ParticipantRegistry` への登録。重複拒否を試験                                      |
| 11  | #323 overlay                   | 達成（描画は未接続） | overlay JSON（81マス・成分・RepairGain・利きの左右・候補比較）。描画は #323 の League GUI が接続する         |
| 12  | benchmark                      | 達成（一部未接続）  | 対称性などの指標、戦術別 exploiter とダイナミックマシンとの特別対局、相対 rating 差。League の Rating と #360 は未接続 |
| 13  | mirror-match experiment        | 達成         | `play_seesaw_match`。同じ入力で同じ軌跡になることを試験                                           |

### 未接続の部分

- #323: League GUI が overlay JSON を読んで描画します。
- #323 系の League 運用（`kadoka/league`）: 複数参加者を通した Rating を求めます。
- #360: スタティックマシンが `shogi::Engine` を実装すれば、`engine_opponent` で対局できます。

## 検証

- `kadoka_seesaw_test`（CTest 名 `kadoka_seesaw_test`）: 左右鏡映、成分、RepairGain、1手・2手・3手の選択、preset、exploiter、Objective、登録表、登録の重複拒否、戦術分類、mirror-match、ベンチマーク、overlay、左右の偏り、戦術別の崩し手、特別対局と rating 差、overlay の候補比較を検査します。
- 検査: `python3 tools/check_json_comments.py --files <変更したC++>` で JSON 風コメントを検査します。

## 関連

- [PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)
- [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)
- [Pure Tree v1](tree/PURE_TREE_V1.md)
