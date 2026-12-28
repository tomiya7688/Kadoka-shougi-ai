# スタティックマシン v1（最初の単位・Core 接続）

- 目的: 着手前後の盤面変化量を最小化する手を選ぶ公式AIを、#359 の BoardDelta の契約を共有して作る。
- 状態: 実装中（Core 接続の公式Pureまで実装。残りは後続単位で、依存先を各項目に明記）
- 最終確認日: 2026-12-28
- 関連: [Issue #360 スタティックマシン](../ai_catalog/ISSUES_428-357.md)、[ダイナミックマシン v1（#359）](tree/DYNAMIC_MACHINE_V1.md)（BoardDelta の正本）、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)
- 範囲: BoardDelta の契約の共有、Core の合法手からの argmin 選択（公式Pure と強さガード変種）、StaticFootprint、累積変化量（CumulativeFootprint）、強制変化量（ForcedChange）、Pure/Reference の識別名、Core 非依存の参照実装（4成分）。
- 対象外（未実装、依存を明記）: 下の「後続単位」を参照。

## 要約

スタティックマシンは「着手前後で盤面状態の変化量が最も小さい手」を選ぶ公式AIです。公式経路では、#359 の `BoardDeltaEvaluator`（10成分）と `extract_features` をそのまま使い、選択だけを argmax から argmin に反転させます。変化量の定義・正規化・重み・版を #359 と共有するため、同じ物差しで最大変化（#359）と最小変化（#360）を比べられます。

Core 非依存の4成分（`piece_placement`・`material`・`control_map`・`mobility`）の参照実装は、argmin・累積・強制変化量・同点処理の純粋関数として残します。公式経路では使いません。

## 構成

公式経路（Core 接続）:

```
StaticMachine::choose(position)
  -> 合法手を1回生成（kadoka_shogi_core）
  -> extract_features(before)                    #359 の特徴量（前局面は1回だけ）
  -> 各手: after_move -> extract_features(after) -> BoardDeltaEvaluator::evaluate(before, after)
                                                 StaticFootprint = signature.total（#359 と同じ）
  -> 強さガードがあれば 最良の材料差 - epsilon 以上の手に絞る
  -> argmin（同点は駒配置の変化量、手の鍵の順） StaticChoice
StaticMachine::search(position, limits)         Engine 結果（depth 1、score_cp は材料差の100倍）
```

- 実装: `tools/static_machine/include/kadoka/static_machine/static_machine_engine.hpp` と `tools/static_machine/src/static_machine_engine.cpp`（CMake の `kadoka_shogi_static_machine_engine`）
- 検証: `tests/static_machine_engine_test.cpp`（CMake の `kadoka_static_machine_engine_test`、12件）
- 依存: `kadoka_shogi_core`（合法手・局面）、`kadoka_shogi_dynamic_machine`（BoardDeltaEvaluator・extract_features）

Core 非依存の参照（4成分）:

```
select_static_move(before, candidates, weights)
  -> board_delta(before, candidate.after)   成分ごとの絶対差
  -> static_footprint(delta, weights)       重み付き合計（StaticFootprint）
  -> argmin（同点処理つき）                 StaticSelection

forced_change(before, candidates, weights)  = 候補の最小 StaticFootprint（nullopt は候補が空）
select_strength_guarded_static_move(before, evaluated, epsilon, weights)
  -> 評価値が 最良値 - epsilon 以上の候補に絞ってから argmin
count_low_delta_moves(before, candidates, threshold, weights)
  -> StaticFootprint が閾値以下の合法手数（StillnessBasin の特徴量の1つ）
tag_transition(footprint, low_threshold, high_threshold)
  -> low / middle / high の遷移タグ（low-transition dataset tags の判定部）
expected_total_delta(OpponentInducedDelta, gamma)
  -> SelfDelta + gamma * OpponentReplyDelta（相手応手の変化量は呼び出し側が集計して渡す）
CumulativeFootprint::add(footprint)         対局全体の Σ StaticFootprint と手数
```

- 実装: `tools/static_machine/include/kadoka/static_machine/static_machine.hpp` と `tools/static_machine/src/static_machine.cpp`
- 検証: `tests/static_machine_test.cpp`（CMakeのターゲット `kadoka_static_machine_test`、12件）
- 依存: 標準ライブラリのみ。Core には依存しない。

## BoardDelta の契約（#359 との共有）

- 公式経路は #359 の `BoardDeltaEvaluator` と `DynamicSignature` を使います。成分・スケール・既定の重み（1.0）・版は #359 のものと同一で、本単位では定義を複製しません。
- 各成分は `|after - before|` の正規化差分です（方向を問わず大きく変わることを嫌うため）。
- `StaticFootprint(a)` は `signature.total` です。ダイナミックマシンの選択と同じ総量を、最小化の側で使います。
- 参照実装の4成分は #359 の契約とは別の距離です。公式経路では使わず、argmin の数学的な性質の検証にだけ使います。

## 既定値（固定の初期値）

- 重み: 全成分 `1.0`（#359 の既定を共有）。理由: 同じ尺度に正規化された特徴量を前提にし、どの成分も優先しない初期値とするため。実測後に見直す（実測の Issue: #360）。
- 同点処理（公式経路、Issue #360 の17節）: 1. BoardDelta の総量、2. 駒配置の生の変化量、3. 手の鍵（移動元の有無・移動元の筋・段・行先の筋・段・打つ駒・成り）の昇順。理由: Issue の指定順に従い、最後の鍵は #359 と同じものにして順序に依らず決まるようにするため。退けた案: 手の鍵だけ（Issue の2番目の基準が抜ける）、合法手の生成順（生成器の変更で結果が変わる）、乱数と評価値による同点処理（公式は決定的とする指定に反するため、研究用に残す）。
- 同点処理（参照実装）: 1. StaticFootprint の昇順、2. 駒配置の変化量の昇順、3. `move_key`（USI表記など）の昇順、4. 候補列の位置の昇順。
- 強さガード（公式経路）: 既定は空（公式Pure）。epsilon の値は持たず、実測後に定義する（実測の Issue: #360）。評価値は #359 と同じく着手した側から見た材料差を使う。理由: #359 の強さガードと同じ評価の代理を使い、両者の比較を揃えるため。
- 候補が空: 公式経路は例外（`invalid_argument`）。参照実装は `nullopt`。理由: 手を作らず、呼び出し側が停止理由を決められるようにするため。
- 不正入力（NaN・無限大・負の値・負の重み・負の epsilon）: `invalid_argument` を送出する。理由: 不正な値で選択を黙って進めないため。
- 正規化: #359 の `kComponentScales` を使う（本単位で別の尺度を作らない）。

## 可逆性と相手応手の変化量（盤面の入力だけで完結）

強い評価器や学習モデルは使いません。どちらも telemetry で、選択規則には使いません（公式の目的は BoardDelta の最小化だけです）。

可逆性（`is_reversible_move`）は「相手が何もしないと仮定して、次の1手で着手前の盤面と持駒へ戻せるか」の真偽値です。打つ手・成る手・駒を取る手と、着手前に王手を受けていた手は不可です。それ以外は、手番を戻した着手後の局面に逆向きの擬似合法手があれば可です。

| 案 | 判定 |
| --- | --- |
| 1手で同じ局面へ戻せるかの真偽値 | 採用。駒の動きの規則だけで決まり、仮の重みが要らない |
| 戻す手の候補との特徴量の距離の最小値（連続値） | 退けた。全逆手の特徴量の計算が要り、距離の定義も Issue に無い |
| 駒の種類だけによる判定（歩・香・桂は不可） | 退けた。成り駒や王手回避を正しく扱えない |

相手応手の変化量（`opponent_reply_delta`）は、着手後の全合法応手の BoardDelta を同じ評価器で求めます。`OpponentInducedDelta` に渡す期待値には平均を使います。相手のモデルを持たないため、応手を一様とみなします。退けた案は、最大（最悪の場合であり期待値ではない）、最小（楽観的すぎる）、評価器による最善応手（強い評価器が必要。依存: #210・#208）です。最小と最大は参考値として返します。

## 依存する後続の Issue

- #210（探索ファミリの共通 Strategy）と #208（共通の AI Strategy・Trainer・Game Adapter 契約）: 強さガードの Eval を材料差から強い評価器へ置き換える接続と、AI 作成ツールの部品化に必要です。本単位は盤面の入力だけで完結させます。
- #359（BoardDelta の正本）: #359 が Threat 成分などの定義を変えると、本AIの選択も同じ定義に追従します（定義を複製していないためです）。

## 累積変化量・強制変化量・識別名

- CumulativeFootprint（Issue #360 の CumulativeFootprint = Σ StaticFootprint(move)）: 1手ごとの StaticFootprint を `add` で足し込み、`total` と `plies` を返す。不正な値は拒否し、状態を変えない。
- ForcedChange（Issue #360 の `min_a BoardDelta(s,a)`）: 公式経路では選ばれた手の `signature.total`（候補の最小）と一致する。参照実装は候補の最小 StaticFootprint を返し、候補が空なら `nullopt` を返す。
- Pure/Reference の識別名: 公式Pure `pure_static_position_v1`（Engine 接続済み）と強さガード変種 `pure_static_position_guard_v1`（Engine 接続済み）。残る識別名は予約のみです。

| 識別名 | 対応 | 状態 |
| --- | --- | --- |
| `pure_static_position_v1`（`kPureName`） | 公式Pure（argmin BoardDelta、強さガードなし） | Engine 接続済み（`StaticMachine`） |
| `pure_static_position_guard_v1`（`kStrengthGuardName`） | 強さガード変種（最良材料差から epsilon 以内に絞る） | Engine 接続済み（epsilon の値は実測後） |
| `pure_min_board_state_delta_v1` | 盤面状態の変化量を最小化する | 識別名のみ（公式Pure と同じ総量。別名の割当は後続単位） |
| `pure_min_control_map_delta_v1` | 利きの変化量を最小化する | 識別名のみ（依存: #359 の control 成分だけを使う選択器） |
| `pure_stillness_basin_v1` | Stillness Basin への入りやすさ | 識別名のみ（依存: Core の局面グラフ） |
| `pure_latent_static_v1` | 学習済み埋め込みの変化量を最小化する | 識別名のみ（依存: 学習モデル。学習は行わない） |
| `pure_static_horizon_v1` | k手先までの累積変化量を最小化する | 識別名のみ（依存: Core の探索の多手先展開） |

## 検証

公式経路（`tests/static_machine_engine_test.cpp`、12件）:

- 選ばれた手の総量が、全合法手の #359 評価器による最小値と一致すること（平手と取り合いの局面）。
- 選択が決定的であり、変化量が #359 の `evaluate(Position, Position)` と一致すること。
- 公式Pureの総量が #359 の最大選択以下になること。
- search が choose と同じ手を返し、深さ1・評価数が候補数と一致すること。
- 合法手が無い局面で search が投了を返し、choose が例外を送出すること。
- 強さガード（epsilon 0）が最良の材料差の手だけを選ぶこと。
- 不正な epsilon（負・NaN・無限大）が拒否されること。
- 識別名（公式Pure・ガード変種・Reference の6件）。
- 同点処理の順（総量、駒配置の変化量、手の鍵）。
- 全合法手の変化量（`footprints`）が候補数と一致し、低変化量の件数と閾値の検査が正しいこと。
- 可逆性の判定（歩の前進・取る手・打つ手・王手回避は不可、飛車の横移動は可）。
- 相手応手の集計が、全合法応手を独立に計算した件数・平均・最小・最大と一致すること。

参照実装（`tests/static_machine_test.cpp`、12件）:

- 変化量が増減どちら向きでも同じ大きさになること。
- 変化量が最小の手が argmin で選ばれること。
- 同点処理（駒配置、`move_key`、位置の順）。
- 候補が空のとき選択が作られないこと。
- 重みを変えると選択が変わること。
- 不正入力が拒否されること。
- 累積変化量が手ごとの合計と手数になり、不正な値で状態が変わらないこと。
- 強制変化量が候補の最小 StaticFootprint と一致し、候補が空なら `nullopt` になること。
- 相手応手を含む合計変化量が `self + gamma * reply` になり、gamma 0 で自分の変化量だけになること。不正な gamma・変化量が拒否されること。
- 遷移タグの境界（low 閾値・high 閾値の値そのもの）と、閾値の順序・不正値が拒否されること。
- Pure/Reference の識別名が6件あり、公式Pureを含み、重複しないこと。

## 後続単位（未実装）

Issue #360 の完了条件のうち、次は本単位の対象外で、依存先を併記します。

- [x] #359 BoardDelta contract の共有（公式経路で `BoardDeltaEvaluator` と `extract_features` を使う）
- [x] argmin selector（Core の合法手から選ぶ `StaticMachine`）
- [x] StaticFootprint（公式経路は `signature.total`）
- [x] CumulativeFootprint（参照実装で実装。Core の対局ループへの接続は後続）
- [x] ForcedChange（公式経路と参照実装で実装）
- [ ] StillnessBasin（部分実装: 公式経路の低変化量の合法手数 `count_low_delta_candidates`。閾値は呼び出し側が指定し、既定値は実測後に定義する（実測の Issue: #360）。局面グラフ・循環の特徴は未実装。依存: #217 の Core の局面グラフ）
- [x] opponent-induced delta（`opponent_reply_delta` が全合法応手の平均・最小・最大を返す。gamma は既定値を持たず実測後に定義（実測の Issue: #360））
- [x] reversibility telemetry（`is_reversible_move`）
- [ ] Anti-Static benchmark（未実装。依存: 対局評価の基盤と対戦相手の Engine）
- [ ] Dynamic vs Static paired benchmark（未実装。依存: #359 の対局評価と Core の対局実行）
- [x] strength-guard variant（公式経路の `StaticMachine` で epsilon を指定すると有効。epsilon の既定値は持たず、実測後に定義する（実測の Issue: #360））
- [ ] latent-static research（未実装。依存: 学習モデル。学習は行わない）
- [ ] incremental Delta Engine 共有（未実装。依存: #359 の Delta Engine。#359 側は全手の再計算で、差分更新の実装がまだ無い）
- [ ] low-transition dataset tags（区分の判定 `tag_transition` は参照実装のみ。公式経路の付与は未実装。閾値は既定値を持たず実測後に定義（実測の Issue: #360）。依存: #359 の `dataset_tags` と閾値の実測）
- [x] Pure/Reference の Engine 接続（公式Pureと強さガード変種。他の識別名は予約のみ）
- [ ] #323 visualization（未実装。依存: #323 の表示基盤）
- [ ] AI creation component（未実装。依存: #359 の BoardDeltaEvaluator の直列化と、重みの版の固定）
- [ ] 対局の評価値による強さの実測（未実装。依存: 対局評価の基盤。学習は行わない）

## 仕様不足（#360）

Issue #360 の本文に、次の値・定義がありません。推測で決めず、未定義のまま残します。実測または仕様の確定の後に定義します（実測の Issue: #360）。

- StillnessBasin の閾値と、局面グラフ上の循環・低接触・構造の揺らぎの計算式。現状は低変化量の合法手数のみを参照実装で持ち、閾値は呼び出し側が指定します。
- gamma の値。集計方法は上の節で平均に決めました。
- 低遷移タグ（low-transition dataset tags）の閾値。現状は境界判定の関数のみで、既定値はありません。
- 強さガードの epsilon の値と、Eval の定義。現状は #359 と同じ材料差（着手した側から見た差）を代理に使い、epsilon は既定で空です。
- ReversibilityScore の連続値の計算式。現状は上の節の真偽値です。
- Static Horizon の k の値と、k手先の期待累積変化量の期待値の定義（相手の応手分布）。未実装です。
- Anti-Static exploiter の対戦相手の一覧と、評価指標（強制変化の頻度・反復率など）の閾値。未実装です。
- AI 作成ツールで重みの版を直列化する形式（ファイル形式と版の付け方）。未実装です。
- 重みの値。Issue は「重みを明示」とのみ書いており、#359 と同じ全成分 1.0 を暫定の既定として使っています（実測後に見直します）。
- latent static の埋め込みモデルの種類と、学習の要否。学習は行いません（D-65）。未実装です。
- incremental Delta Engine の共有。#359 側に差分更新が無いため、本単位では全手の再計算のみです。

## 検証の範囲（未実施）

- 学習や対局の実行は行っていません。Dynamic vs Static の対局比較、Anti-Static の対局、強さの実測は、対局評価の基盤が main に入った後の単位で行います。
