# 星屑の標本箱 v1（Quality Diversity 発展型AI）

- 目的: Issue #556 の星屑の標本箱（MAP-Elites 型の方策アーカイブを主資産にする発展型AI）の設計と、実装の範囲・未実装の範囲を定めます。
- 状態: v1 基幹実装（アーカイブ・記述子・選択・Core adapter・Registry 登録・単体試験）。性能比較と学習の接続は未実装です（後述の未実装一覧）。
- 最終確認日: 2026-12-24

## 要約

星屑の標本箱は、方策（手の評価の重みの組）を記述子の区画ごとに1体ずつ保存し、対局の経験で品質を更新し、局面と相手に応じて標本を選ぶ発展型AIです。品質は勝敗を主軸にし、多様性だけで弱い方策を採用しません。

基幹は次の4つです。

1. 方策 `StrategyParams`（駒の重み%と手数の重み）。
2. 記述子 `Descriptor`（戦型・攻守・局面難度の3軸、36区画）。
3. 標本箱 `SpecimenArchive`（区画ごとに品質の最も高い標本を1体保存する）。
4. Core adapter `StardustSpecimenEngine`（選ばれた標本の評価で、固定深さのminimaxを行う。標本が無ければ既定の方策に戻す）。

固有手法の対照（純粋版 `pure_quality_diversity`、#473）との比較、除去 ablation、先後交換、未見相手の試験は、この v1 では行いません（未実装一覧を参照）。

## 対象と範囲

- 対象: `tools/stardust_specimen/`（純粋な箱とadapter、対局計画の純粋関数）、`tests/stardust_specimen_test.cpp`（単体試験）、`CMakeLists.txt` の登録。
- 対象外: 対局ツール、学習データの作成、Rating・League への登録、方策の保存形式（JSON）、外部棋譜の利用。
- 正式参加は別承認（Issue #556 の本文どおり）。名前「Tomiya stardust specimen AI」は提案で、ユーザーの確定前です。

## 方策と評価（確定）

- `StrategyParams.material_percent`: 駒の価値に掛ける%。範囲は 50〜150、既定 100。
- `StrategyParams.mobility_weight`: 葉で手番側の合法手数に掛ける重み。範囲は 0〜30、既定 0。
- 評価: `MaterialEvaluator` の値 × `material_percent` / 100（整数の切り捨て）＋ `mobility_weight` × 手番側の合法手数。手番側の視点で返します。
- 既定の方策は `material_percent = 100`、`mobility_weight = 0`（駒得だけの評価。標本が無い時に使う）。
- 探索は固定深さ（既定 2。`depth_limit` が 1 以上ならその値、0 のときは既定値 `minimax_depth` に置き換える）のnegamaxで、αβ剪定は使いません（対照の単純さを保つため）。

## 記述子（決めた値と根拠）

区画は「戦型 4 × 攻守 3 × 局面難度 3 = 36」です。方策の行動の計測（捕獲数など）は未実装のため、軸は方策の2つの重みと局面の合法手数から決めます。

| 軸 | 区分 | 決め方 | 根拠 |
| --- | --- | --- | --- |
| 戦型（style） | 4 | `min(3, mobility_weight / 8)` | 手数の重みが大きいほど、手数を広げる戦型とみなす。区分の幅 8 は、範囲 0〜30 を4分割した暫定値（#556） |
| 攻守（attack） | 3 | `material_percent < 90` で攻(0)、`90〜110` で中(1)、`111` 以上で守(2) | 駒の重みを下げると駒を取られにくさより攻めを優先する、と読む。境界 90・110 は暫定値（#556） |
| 局面難度（difficulty） | 3 | 合法手数が 20 以下で0、51 以上で2、それ以外は1 | 手数が多い局面ほど選択が難しい、とみなす。境界 20・51 は暫定値（#556） |

- 区画の番号は `(difficulty * 4 + style) * 3 + attack` です。
- 駒交換の軸は v1 では入れません（未実装一覧 #556）。

## 品質と経験からの調整（確定）

- 品質は勝敗の比率を事前分布で縮めた値です。`q = (勝ち + 0.5 × 引き分け + K × 0.5) / (対局数 + K)`。`K = 10` は暫定値（#556）。
- 相手ごとの品質は、全体の品質へ縮めます。`q_相手 = (相手での得点 + K × q_全体) / (相手での対局数 + K)`。相手の識別子が空なら全体の品質を使います。
- 区画の更新: 候補の品質が現在の標本より厳密に高い時だけ置き換えます。同点は現在の標本を残します（経験の少ない標本の入れ替わりを防ぐ）。
- 対局結果の反映は `record_result` が、その区画の標本の対局数と得点を増やします。どの区画の標本を更新するかは、対局の時に使った記述子で決めます。

## 選択規則（確定）

1. 局面の難度区分と一致する区画の標本の中で、相手に応じた品質が最も高いものを選ぶ（同点は区画番号の小さい方）。
2. 該当の区画が空なら、全区画の標本から同じ基準で選ぶ（難度の違う標本の再利用）。
3. 標本箱が空なら、既定の方策を使う（合法fallback。標本が無いことは例外にしない）。

## Core adapter と予算（確定）

- `StardustSpecimenEngine` は `shogi::Engine` を実装します。合法手は `generate_legal_moves`、局面遷移は `after_move` を使い、独自の合法手生成をしません。
- 合法手が無ければ詰み相当の結果を返します（`no_legal_moves`）。
- 予算はノード数の上限（既定 20000、暫定値 #556）と、任意の時間上限です。時間上限は毎ノードで確かめ、時間 0 なら最初のノードで打ち切ります。`depth_limit`・`node_limit` が 0 の時は、既定値（`minimax_depth`・`default_node_limit`）に置き換えます。上限に達したら、評価途中の根手を捨てて、評価が終わった根手の最良を返します。1つも終わらなければ合法手の先頭を返します（合法fallback）。
- 取消は `request_cancel` で立て、`clear_cancel` で下ろす旗です（別スレッドから立ててよい）。旗が立っている間は、探索の各ノードの前に確かめ、ノードを数えずに打ち切ります。取消は時間上限より優先し、停止理由は `cancel` になります。取消後は `clear_cancel` を呼べば、同じ局面と制限で通常と同じ結果に戻ります。
- 停止理由（`info` の `stop=`）は `completed`・`budget_exhausted`・`cancel`・`fallback` の4つです。
- 選んだ標本の区画と、使った方策は `info` に書きます。

## Registry 登録（確定）

- family: `stardust_specimen`、種別: `classical`、層: `raw`、model_id: `stardust_specimen`、model_version: `v1`。
- 標本箱の内容（区画ごとの方策・対局数・得点）を正規化し、`compute_config_hash` で archive の digest にします。この digest は `search_config_hash` に含めます（Participant に model_digest の項目は無いため）。標本箱が変わると個体のIDも変わります。
- `search_config_hash` は、探索設定（`minimax_depth`・`default_node_limit`）と archive の digest から作ります。

## 未実装（Issue 番号つき）

- 駒交換の記述子の軸（捕獲数の計測が必要）: #556
- 独立データ recipe（学習データの作成手順を本体から切り離す）: #556
- 対局ツール（固定 seed の対局を実行し、結果を `specimen_outcome` で変換して `record_result` へ渡し、比較の結果を書く。先後交換の計画と結果の変換は `match_plan.hpp` で作成済み）: #556
- 方策アーカイブの保存形式（JSON）と、外部棋譜を補助に使う仕組み: #556
- 純粋版 `pure_quality_diversity`（#473）との同予算比較（#473 の対象の実装がリポジトリに無いため未着手）、固有手法を外したablation、先後交換と未見相手の対局の実行: #556
- 強さの測定（速度・メモリ・棋力）と、正式参加の承認: #556（別承認）

## 対局計画（先後交換・未見相手の純粋部品）

- 対象: `kadoka/stardust/match_plan.hpp`。対局の実行や結果の保存は含みません。
- `make_color_swapped_plan(標本, 相手, rounds_per_pair)`: 組（標本・相手）ごとに、標本が先手の対局と後手の対局を交互に並べます。件数は 標本数 × 相手数 × rounds_per_pair × 2 です。空の入力、または `rounds_per_pair` が 1 未満なら `std::invalid_argument` を投げます。`rounds_per_pair` の既定値は持ちません。
- `split_unseen_opponents(全相手, 学習で見た相手)`: 全相手の順に、見た相手（seen）と未見の相手（unseen）へ分けます。同じ識別子は1回だけ入れ、見ていない識別子（学習側のみ）は結果に入れません。
- `specimen_outcome(GameResult, 標本が先手か)`: 先手・後手の視点の結果を、標本側の `Outcome` に変換します。引き分けは手番に関係なく `Draw` です。変換した結果は `SpecimenArchive::record_result` に渡せます（対局ツールとの接続は未実装）。

## 検証

- 単体試験 `kadoka_stardust_specimen_test`: 難度区分の境界、記述子の区分、標本の置き換えと同点の扱い、品質の更新、相手別の選択、区画が空の時の fallback、合法手ゼロ、予算切れ、取消と取消後の再開、決定性、Registry 登録、先後交換の対局計画と未見相手の切り分けを確かめます。
- 実装の完了条件（Issue #556 の本文）のうち、対局の比較と学習の接続は上の未実装一覧に残します。
