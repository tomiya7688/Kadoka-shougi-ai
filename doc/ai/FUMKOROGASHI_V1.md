# フンコロガシ v1

- 目的: Issue #342 のフンコロガシ（間宮久夢流を核とする入玉志向の Oddball 公式AI）の v1 の仕様と、完了条件ごとの達成状況を定めます。
- 状態: v1 実装（Registry 登録・GUI 画面・Merry Slime への接続は未接続）
- 最終確認日: 2026-12-28

## 要約

`kadoka::fumkorogashi` は、入玉と玉の前進を評価する純粋関数と、Core の合法手・王手・持将棋を使う局面評価、着手選択、参照AI、対抗集団、benchmark、出力データを提供します。着手選択は、宣言勝ちと即詰みを先に確認し、安全下限と棒玉の制約の中で WinValue + λ × IdentityScore が最大の手を選びます。重みと閾値はすべて実測前の仮値です（#342）。棋力と入玉成功率は未測定です。

## 目的と非目標

- 目的: 入玉を勝利へ変換するための評価値を、成分ごとに説明可能な形で計算すること（Issue #342 の EnteringKingValue 等の式どおり）。
- 目的: 棒玉の同一性（strategy_identity）を満たす候補の中で、WinValue と IdentityScore の重み付き和が最大の手を、安全下限の制約の下で選ぶこと。
- 非目標: 学習モデルの作成。入玉の宣言・持将棋の判定は本モジュールで作らず、Core の判定をそのまま使います。

## 実装範囲

| 関数                          | 式                                                                                                                                                                                                                                              | 入力の範囲             |
| --------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------- |
| `entering_king_value`       | 正の7成分（entry_probability・survival_after_entry・enemy_camp_mobility・piece_point_retention・supporting_piece_penetration・declaration_feasibility・opponent_mate_difficulty）の和から減点3成分（entry_trap_risk・material_deficit・counter_declaration_risk）の和を引く | 全成分 [0, 1]        |
| `active_king_value`         | 正の6成分の和から減点4成分の和を引く                                                                                                                                                                                                                            | 全成分 [0, 1]        |
| `corridor_score`            | 正の4成分の和から減点3成分の和を引く                                                                                                                                                                                                                            | 全成分 [0, 1]        |
| `check_tax`                 | 4成分の和                                                                                                                                                                                                                                          | 0 以上              |
| `identity_score`            | 3成分の和                                                                                                                                                                                                                                          | 0 以上              |
| `should_push_forward`       | forward_value > tax のときだけ true（同値は押さない）                                                                                                                                                                                                        | 有限値               |
| `select_identity_candidate` | 制約の内側かつ tactical_safety ≥ 安全下限の候補から WinValue + λ × IdentityScore が最大の添字を返す。同点は添字の小さい方                                                                                                                                                          | λ ≥ 0、安全下限 [0, 1] |

成分は既定の重み 1.0 で合計します。範囲外・非有限・負（該当する成分）は `std::invalid_argument` で拒否します。

## 数値の根拠

- 式の係数は Issue #342 に明記がないため、重みは全成分 1.0 としました（式そのものに係数が無い）。
- 安全下限 `kDefaultSafetyFloor = 0.5` は、既存の類似実装 `bad_move_evaluator` の `SafetySelectionConfig::unsafe_threshold`（0.5）と同じ桁に合わせました（#342）。
- λ は Issue #342 で「自動調整」とされており、固定値を定めません。呼び出し側が引数で与えます。

## 局面評価と着手選択

段数は自陣最下段を 0 とし、6 以上を敵陣、2 を三段玉とします。後手は向きを反転します。

| 対象                    | 内容                                                                                        |
| --------------------- | ----------------------------------------------------------------------------------------- |
| King-Forward Territory | 前進段数、前線との差、支援・護衛、王手数、逃げ場、詰み網、可動性、接触、敵の近さ、前方の安全を平均して親和度にします                                |
| 状態                    | Dung Beetle State は危険な状態（TRAPPED、CHECK_STORM）を優先します。Kyumu State は敵陣、後退、段数、金銀角の位置の順に決めます |
| Forward Corridor      | 味方の駒と相手の利きが無い升を節にし、費用 4.5 - CorridorScore の最短経路を敵陣まで探します                                  |
| Escort System         | 守られた隣接升、護衛の周りの空き、隣接護衛の駒価値、後方の退路、詰まりを評価します                                                 |
| Check Economy         | 相手の王手を列挙し、玉の応手の割合、王手の数、後退量、応手1以下の割合を CheckTax にします                                        |
| Mate Horizon          | 王手の連続だけを調べます。通常は1手、段数3以上は3手で予算を4倍にします。予算切れは「不明」です                                         |
| 退却と再前進                | 安全度が下限未満なら退却、護衛0なら立て直し、後退の経験があれば再前進とします                                                   |
| 同一性の制約                | 最高段数から1段（退却中は3段）を超える後退と、CheckTax に見合わない玉の前進を制約外にします                                       |

着手選択の入力は局面・履歴・予算・seed、出力は着手・停止理由・方針・状態・版つき trace です。制約を満たす手が無ければ、安全度と WinValue の和が最大の代替手を指し、理由を `IdentityFallback` にします。取消と合法手なしは着手を返しません。

## 仕様の選択と理由

- WinValue: 駒価値の浅い αβ 探索の値を tanh で [-1, 1] にします。生の駒価値では λ × IdentityScore が効かなくなるため、この形にしました。
- 経路: 一直線の前進と経路探索を比べ、単純な直進を禁じる Issue の §5 に合うので経路探索を選びました。
- 詰み: 全幅探索と王手限定を比べ、予算内で深く読める王手限定を選びました。受けの見落としは出ませんが、王手でない詰めろは検出しません。
- λ: 固定値と帰還調整を比べ、Issue の「自動調整」に合わせて `adjust_lambda` を用意しました。同一性が目標未満なら +0.1、そうでなく勝率が目標未満なら -0.1 で、[0, 4] に収めます。
- 手数の上限: benchmark は呼び出し側の上限で打ち切り、引き分けにします。

## 対抗集団と benchmark

- Anti-Bougyoku population は9種類の方策です（連続王手、捨て王手、退路遮断、護衛はがし、遠隔駒の狙い、詰み網、玉の孤立、偽の回廊、前進玉の罠）。負けた対局の終盤は分類と生成元を付けて hard dataset にします。
- Constrained Supremacy は、棒玉制約の相手と無制約の相手を分けて測ります。先後を入れ替え、入玉勝ちと通常勝ちを分けて数えます。General Gap は無制約の相手への Elo 差の符号を反転した値です。
- Pure/Reference は `pure_bougyoku_policy_v1`、`pure_active_king_v1`、`pure_forward_king_corridor_v1`、`pure_bougyoku_constrained_search_v1` です。
- 指標は `measure_match` と `calibration_error` で求めます。

## 接続部分（未接続）

| 接続口                                             | 依存                             |
| ----------------------------------------------- | ------------------------------ |
| 学習埋め込みの類似度（`EmbeddingSimilarity`）                 | #342 の学習モデル                    |
| `Policy` と参照AIの識別子の Registry 登録                  | Registry（#217 以降の AI 登録）        |
| `visualization_json` の画面表示と Oddball leaderboard | #323                           |
| `stress_positions` の利用側                          | #16 Merry Slime                |

原典由来の局面を分ける provenance つきの歴史データは、資料の収集が必要なため含みません（#342）。

## 完了条件の達成状況

- [x] King-Forward Territory: `king_forward_territory`
- [x] ActiveKingValue: `active_king_features`、`active_king_value`
- [x] Forward Corridor: `find_forward_corridor`
- [x] Escort System: `evaluate_escort`
- [x] Check Economy: `analyze_checks`、`check_tax`、`should_push_forward`
- [x] Mate Horizon: `solve_mate`、`mate_budget_for`
- [x] Tactical Retreat / Second Advance: `decide_king_plan`（学習による調整は未実施）
- [x] Identity Constraint: `choose_kyumu_move`、`adjust_lambda`
- [x] Anti-Bougyoku population: `make_anti_policy`
- [x] Constrained Supremacy benchmark: `run_constrained_supremacy`（長い対局での測定は未実施）
- [x] Pure/Reference: `choose_pure_move`
- [x] #323 Oddball visualization: 表示用データのみ。画面への接続は #323
- [x] Merry Slime stress-test integration: 局面の供給のみ。利用側への接続は #16

## 試験

- `tests/fumkorogashi_scoring_test.cpp`: 各式の和差、同値、同一性制約の選択、不正入力の拒否を確かめます。
- `tests/fumkorogashi_board_test.cpp`: 固定局面の評価、停止理由（取消・即詰み・合法手なし・宣言）、seed の再現性、参照AI、対抗集団、短い対局の benchmark、出力データを確かめます。
- 試験は Release でも評価するため、`assert` を使いません。

## 関連

- 索引: [doc/README.md](../README.md)
- 対象Issue: #342（フンコロガシ）。依存: #217 Core（利用済み）、#323 GUI、#16 Merry Slime。
