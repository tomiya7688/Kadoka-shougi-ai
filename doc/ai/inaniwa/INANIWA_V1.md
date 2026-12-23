# 今年は不作だなあ（稲庭戦法）盤外指標 v1

- 目的: 稲庭戦法の公式AI「今年は不作だなあ」（Issue #347）の盤外指標（待機資源・打開責任・強制的な手・反撃・離脱・引き分け化・領域の値）を、純粋関数として定めます。
- 状態: v1 仕様（指標の式は実装済み。個体・Core接続・学習は後続。仮の値は #347 で実測後に定めます）
- 最終確認日: 2026-12-23
- 関連: [今年は不作だなあ（Issue #347）](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/347)、[かたいやつ用 Badness / Risk 評価I/F v1](../katai_yatsu/BAD_MOVE_EVALUATOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

「今年は不作だなあ」は、稲庭戦法の形（低い陣形、待機、打開責任の押し付け）を保ちながら、勝率を最大化する Oddball 専門 AI です。v1 では、その思想を測る指標を盤面に依存しない純粋関数として `kadoka::inaniwa` に実装します。呼び出し側が局面から数えた特徴量を受け取り、0 から 1 の値か、判定結果を返します。

v1 で実装するのは次の 9 つです。

1. 由来区分（確認済み・再構成・AI生成）と時間制御の区分
2. 待機資源（WaitingReserve）と、往復の禁止（repetition farming）
3. 打開責任（BreakResponsibility）
4. 強制的な手（ForcedCommitment）
5. 反撃の発動（CounterattackTrigger）
6. 稲庭形の離脱判定（Stay / Exit）と、Pwin・戦術的安全度の下限
7. 負けを引き分けに変えた割合（LossToDrawConversion）
8. 稲庭形の領域の値（InaniwaAffinity）

盤面から特徴量を数える部分（Core 接続）、対局による評価、学習、GUI は後続です。

## 基本思想

- 目的は勝率の最大化です。稲庭形の維持は制約として扱います。
- 制約を満たしたまま勝つことを目指します。制約を外して一般の戦法へ移ることは、判定の結果として記録します。
- 「待つこと」自体は目的ではありません。相手に悪い形で先に動かせることが目的です。
- 時計は一要素に格下げします。時間制御ごとに Rating を分けて記録します。
- draw は win ではありません。繰り返しによる引き分けを狙う行為（repetition farming）は禁止します。

## 指標の定義（v1）

すべての入力は有限で、値の範囲は各項目の定義に従います。範囲外または非有限の値は `std::invalid_argument` で拒否します。

### WaitingReserve

`WaitingReserve = 安全な戻せる手 + 玉・飛・金の安全な往復 + 手数を変えない組み替え`

- 単純な無限往復は資源に数えません。
- `is_repetition_farming`: 往復回数が `max_waiting_cycles` を超えたら禁止とみなします。上限ちょうどは許します。既定値は 4 で、仮の値です（#347）。

### BreakResponsibility

`BR = (自分の有効な待機 + 相手の打開圧) / (上の値 + 相手の有効な待機 + 相手の安全な改善 + 自分の陣形の崩れ)`

- 相手の打開圧は、相手の攻めの準備と不可逆な踏み込みの和です。
- 分母が 0 の局面は中立の 0.5 を返します。この既定値は仮です（#347）。
- 値は常に [0, 1] に収まり、相手が待てるほど、または自分が崩れるほど下がります。

### ForcedCommitment

`ForcedCommitment = min(1, (不可逆な歩の突き出し + 駒の犠牲 + 陣形の弱体化 + 玉の露出 + 伸びすぎ) / full_value)`

- `full_value` の既定値は 8 で、仮の値です（#347）。

### CounterattackTrigger

`CounterattackValue = 相手の伸びすぎ + 玉の露出 + 攻め駒の消耗 + 戦術的利得 - 離脱の代償`

- 各項目は [0, 1] です。値が閾値以上なら発動します。閾値の既定値は 1.0 で、仮の値です（#347）。
- 値は負にもなり得ます（代償が大きい場合）。

### Exit（StayValue と ExitValue）

判定は次の順に行います。

1. Pwin が `pwin_floor` 未満、または戦術的安全度が `safety_floor` 未満なら離脱します（`HardFloor`）。
2. `ExitValue > StayValue` なら離脱します（`ValueComparison`）。
3. それ以外は維持します。同点も維持します（`StayKept`）。

下限の既定値は Pwin 0.3、安全度 0.5 で、どちらも仮の値です（#347）。

### LossToDrawConversion

`LossToDrawConversion = 負けから引き分けに変えた数 / 負けの数`

- 負けが 0 のときは値を返しません（`nullopt`）。
- 引き分けを勝ちとして数えません。この指標は勝率とは別に記録します。

### 由来区分と時間制御

- 由来は `SourceConfirmed`（出典で確認済み）、`Reconstructed`（資料から再構成）、`AiGenerated`（AIが生成）に分けます。混ぜません。
- 時間制御は `NoIncrement`、`Increment`、`Byoyomi`、`FixedPerMove`、`LongTime`、`Consultation`、`Analysis` に分けます。`Consultation` は Issue の表記 con の意味が未確定のため仮の区分です（#347）。

### InaniwaAffinity（Territory の値）

6 項目の特徴量を、すべて「高いほど稲庭寄り」にそろえて、等しい重みで平均します。

| 項目                          | 向き                     |
| --------------------------- | ---------------------- |
| `pawn_line_preservation`    | そのまま（歩の線を保つほど稲庭寄り）     |
| `low_rank_compactness`      | そのまま（低く平らなほど稲庭寄り）      |
| `waiting_move_availability` | そのまま（待機手の余裕が多いほど稲庭寄り）  |
| `opponent_break_availability` | 1 から引く（相手の打開手段が多いほど遠い） |
| `king_exposure`             | 1 から引く（玉の露出が多いほど遠い）    |
| `long_range_penetration_risk` | 1 から引く（遠隔からの侵入が多いほど遠い） |

等しい重みは仮の値です（#347）。重みの設定化は後続です。

## 完了条件の状態

Issue #347 の 17 項目の状態は次のとおりです。

| 完了条件                              | 状態                                         |
| --------------------------------- | ------------------------------------------ |
| historical lineage research       | 未着手（出典の調査と provenance の記録が必要。後続） |
| Inaniwa Territory                 | v1 実装（指標の式のみ。盤面からの特徴量抽出は後続）       |
| Modern Inaniwa optimizer          | 未着手（後続）                                    |
| Break Responsibility              | v1 実装（式のみ）                                 |
| Waiting Move Economy              | v1 実装（資源の合計と往復禁止）                         |
| Forced Commitment                 | v1 実装（式のみ）                                 |
| anti-Inaniwa exploiter population | 未着手（後続）                                    |
| repair loop                       | 未着手（後続）                                    |
| counterattack trigger             | v1 実装（式と閾値判定）                              |
| exit policy                       | v1 実装（下限の優先と比較）                            |
| repetition/draw policy            | v1 実装（往復禁止と LossToDrawConversion）          |
| time-control matrix               | v1 実装（区分の定義のみ。Rating の分離は後続）               |
| historical reconstruction dataset | 未着手（後続。由来区分のみ v1 で定義）                      |
| constrained/general benchmarks    | 未着手（対局の実行基盤が前提。後続）                         |
| Pure/Reference                    | 未着手（個体と対局の基盤が前提。後続）                        |
| #323 visualization                | 未着手（後続）                                    |
| #16 stress-test integration       | 未着手（後続）                                    |

## 前提不足と後続

- Core 接続: 盤面から待機手・打開手・玉の露出などを数える処理は、Core の合法手と局面の履歴を使います（Issue #217 の Core）。v1 では盤面に依存させず、数えた結果だけを受け取ります。特徴量の抽出は後続です。
- 対局の実行基盤: 個体の Registry 登録、固定条件の対局、Constrained/General の比較は、既存のリーグ基盤（[AIリーグ対局 Scheduler v1](../LEAGUE_MATCH_SCHEDULER_V1.md)、[Rating Store v1](../LEAGUE_RATING_STORE_V1.md)）を使う後続作業です。
- 学習: Modern Inaniwa optimizer と anti-Inaniwa exploiter は学習を伴います。学習の仕様は本文書の範囲外です。
- 実測: 仮の値（往復上限、閾値、下限、重み）は #347 で実測後に定めます。

## 非対象

- 盤面からの特徴量の抽出、探索との接続、個体の登録
- 対局の実行、Rating の更新、Champion 昇格
- 歴史資料の調査そのもの（出典の収集は後続で行い、由来区分で分けて記録します）
- GUI の表示（#323）と #16 のストレステスト

## テスト

`tests/inaniwa_metrics_test.cpp`（CTest 名 `inaniwa_metrics_test`）で次を検証します。

- 由来と時間制御の識別名が空でなく、重複しない。
- 待機資源の合計、往復の上限（ちょうどは許し、超えると禁止）、負の入力の拒否。
- 打開責任が相手側に寄り、相手が待てると下がり、資源が無ければ 0.5 を返す。
- 強制的な手の正規化と 1 での頭打ち、不正な設定の拒否。
- 反撃の式、閾値ちょうどの発動、範囲外の拒否。
- 離脱で Pwin と安全度の下限が価値より優先され、同点は維持される。
- 引き分け化の割合、負けが 0 のときの nullopt。
- 領域の値が、稲庭寄りの特徴で 1、遠い特徴で 0 になる。

## 関連

- [今年は不作だなあ（Issue #347）](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/347)
- [かたいやつ用 Badness / Risk 評価I/F v1](../katai_yatsu/BAD_MOVE_EVALUATOR_V1.md)
