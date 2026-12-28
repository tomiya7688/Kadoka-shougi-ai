# シーソー v1

- 目的: Issue #369 のシーソー（盤面の左右対称性を追求する公式AI）の仕様と、完了条件ごとの達成状況を定めます。
- 状態: v1 実装（一部未達あり。達成状況は後述）
- 最終確認日: 2026-12-28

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
- `run_seesaw_benchmark`: 複数局面で exploiter 対局を行い、次の指標を集計します。平均合成値、崩し直後の RepairGain の平均、残存非対称度の平均、中央の手の割合、回復手数の平均、相手の手の強制性（王手・成り・取る手の割合）、手の多様性（全手の USI のうち異なるものの割合）。

## overlay（#323 向け）

`build_symmetry_overlay_json` は、81マスの左右対応（`mirror_file` と一致フラグ）、各成分、RepairGain、残存非対称度、選んだ手、一般AIの最善手の有無を JSON 文字列にします。描画そのものは #323 の League GUI の担当です。

## Pure/Reference の登録

`seesaw_references()` は次の6件を登録表とします（ID は重複しません）。

- `pure_lr_piece_symmetry_v1`、`pure_lr_shape_symmetry_v1`、`pure_lr_control_symmetry_v1`
- `pure_composite_symmetry_v1`、`pure_symmetry_repair_v1`、`pure_symmetry_trajectory_v1`

`register_seesaw_references` は、各個体を `kadoka::best::ParticipantRegistry` へ登録します。探索設定の hash は、重み・preset・深さ・集約・割引・閾値の文字列から作ります。オーケストレーターと時間制御は使わないため、`none` の固定 map を hash の入力にします。同じ個体の再登録は Registry が `invalid_argument` で拒否します。

## 完了条件の達成状況（Issue #369）

| No. | 完了条件                           | 状態        | 根拠                                                                                                   |
| --- | ------------------------------ | --------- | ---------------------------------------------------------------------------------------------------- |
| 1   | LR MirrorTransform             | 達成        | `mirror_square`・`mirror_lr`。`mirror_lr` の2回適用の一致を試験                                                  |
| 2   | ownership-aware piece symmetry | 達成        | `piece`・`ownership` 成分。試験あり                                                                          |
| 3   | shape symmetry                 | 達成        | `shape` 成分（成り・馬・龍を抽象化）                                                                               |
| 4   | control/mobility symmetry      | 達成        | `control`（利きマップ）・`mobility`（筋別可動手数）成分                                                                |
| 5   | composite normalization        | 達成        | 重みの正規化平均。`validate_symmetry_weights` で不正値を拒否                                                         |
| 6   | RepairGain                     | 達成        | `repair_gain`・残存非対称度。軌跡に記録                                                                           |
| 7   | 1-ply selector                 | 達成        | `select_seesaw_move`（depth = 1）。同点の扱いを試験                                                             |
| 8   | multi-ply symmetry search      | 達成（深さ2まで） | depth = 2、`Expected`・`WorstCase`、割引。3手以上は仕様外                                                         |
| 9   | anti-symmetry exploiter        | 部分        | 合成値を最も下げる1手の選択と戦術ラベルの記録は達成。強制王手列・犠牲の探索は未実装（依存: Core 探索 #217）（後述）                                     |
| 10  | Pure/Reference registration    | 達成        | 6件の登録表と `ParticipantRegistry` への登録。重複拒否を試験                                                           |
| 11  | #323 overlay                   | 部分        | overlay JSON（81マス・成分・RepairGain・選んだ手）は達成。描画は未実装（依存: League GUI #323）                                 |
| 12  | benchmark                      | 部分        | 対称性・RepairGain・残存非対称度・中央の手・回復手数・強制性・多様性は達成。Rating と対 exploiter の成績は未実装（依存: League 対局・Rating 保存 #323） |
| 13  | mirror-match experiment        | 達成        | `play_seesaw_match`。同じ入力で同じ軌跡になることを試験                                                                |
| 14  | 予算・取消・seed の入出力                | 未実装       | シーソーは決定的で乱数を使わないため seed は不要。予算と取消は時間制御の仕様に依存する（依存: TIME_CONTROL_V1、Core の取消 API）                     |

### 未実装（依存）の一覧

- 強制王手列・犠牲の探索（依存: Core 探索 #217）。現状は1手先の合成値最小化と戦術ラベルまで。
- overlay の描画（依存: League GUI #323）。データ契約は `build_symmetry_overlay_json` で完了。
- Rating と対 exploiter の成績（依存: League 対局・Rating 保存 #323）。`play_seesaw_match` と `run_seesaw_benchmark` が入力の軌跡を出す。
- 予算・取消（依存: TIME_CONTROL_V1）。`select_seesaw_move` は時間制御を受けず、合法手が無い時は `no_legal_moves` を返す。

### 部分・未達の理由

- 9: 現在の exploiter は1手先の最小化です。犠牲や強制王手の列を読む探索は、探索器（#217 の Core 探索）の上に別途設計が必要です。戦術ラベルで観測できる範囲に留めています。
- 11: overlay のデータ契約までを本 Issue の範囲とします。描画は #323 の仕様と GUI 実装に従います。
- 12: Rating とシーソー対他AIの成績は、League の対局結果と Rating 保存（#323 系・`kadoka/league`）を前提にします。本 Issue の対局実験は、その入力を作るための軌跡を出します。

## 仕様不足の判断（#369）

Issue #369 の本文だけでは決まらない点について、案を比べて1つを選びました。選んだ案は既定値として実装し、実測や依存先の完成で変える場合は本文書を更新します。

- 持駒の評価:
  - 案A: 持駒の左右差を合成値の成分に加える（重みと式が未定のため退けます）。
  - 案B: 持駒は合成値に入れず、材料の比較（生存条件）でのみ使う。
  - 選択: 案B。v2 仕様の「王手回避と持駒を別扱い」に従い、盤面の左右対称性と材料の釣り合いを分けるためです。
- 合成値の重み初期値:
  - 案A: 5成分の等重み（1.0）を既定値とし、設定化する。
  - 案B: 成分ごとに根拠を置いて重みを決める（根拠となる実測データがまだないため退けます）。
  - 選択: 案A。特定の成分を優先する根拠がないため、等重みで成分の寄与を隠さないためです。採用の可否は #428 の採用条件（同一条件の未学習評価での改善）で判定します。
- 採用閾値（修復率・対称性）:
  - 案A: 数値の閾値を今決める（根拠がないため退けます。閾値の緩和も行いません）。
  - 案B: 閾値を置かず、同一条件の比較で固有目的（平均合成値・RepairGain）が増えたかを符号で判定する。
  - 選択: 案B。Issue 本文の「閾値は実測後に定義する」に従い、数値を先に作らないためです。
- 予算・取消:
  - 案A: 予算と取消を引数で受け取り、時間切れで打ち切る（TIME_CONTROL_V1 と Core の取消 API が未確定のため退けます）。
  - 案B: 深さを 1 か 2 に限り、探索量を合法手数の二乗で有界にする。時間制御は依存先に任せる。
  - 選択: 案B。現行の実装がこれに当たり、依存先が決まるまで打ち切りを作りません。取消の依存先は TIME_CONTROL_V1 と Core の取消 API です。
- 強制王手列の探索範囲:
  - 案A: 深さを広げて犠牲や王手列を読む（#217 の Core 探索の仕様が未確定のため退けます）。
  - 案B: 深さ 2 までを上限にし、戦術ラベルの観測までに留める。
  - 選択: 案B。依存先（#217）が決まるまで、読む範囲を仕様より広げません。
- 「内部型・設定は提案」: 型と設定の名前は本文書の実装の名前を正とし、契約の変更は本文書の更新と同じ作業で行います。
- 重みの推定と自動調整:
  - 案A: 最良の重みを自動で探索して調整する（目的関数・評価データ・採用閾値が未定のため退けます）。
  - 案B: 今は実装せず、重みは設定値のまま扱う。
  - 選択: 案B。Issue 本文に定義がなく、#428 の採用条件で判定できる形になるまで実装しません。

## 検証

- `kadoka_seesaw_test`（CTest 名 `kadoka_seesaw_test`）: 左右鏡映、成分、RepairGain、1手・2手の選択、preset、exploiter、Objective、登録表、登録の重複拒否、戦術分類、mirror-match、ベンチマーク、overlay を検査します。
- 検査: `python3 tools/check_json_comments.py --files <変更したC++>` で JSON 風コメントを検査します。

## 関連

- [PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)
- [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)
- [Pure Tree v1](tree/PURE_TREE_V1.md)
