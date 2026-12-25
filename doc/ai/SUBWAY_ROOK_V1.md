# 地下鉄言霊線 v1（Issue #338）

- 目的: 地下鉄飛車の「降下→横移動→敵陣への出口」という路線構造を、局面の特徴量と升の graph で扱う公式AIの仕様と実装状況を示します。
- 状態: v1 実装中（完了条件のうち一部は外部依存のため未実装。下の「完了条件の達成状況」を正本とします）
- 最終確認日: 2026-12-24
- 関連: [Pure 参照 AI 設計](../development/PURE_REFERENCE_AI_DESIGN.md)、[Simulated Annealing の名前なし手法（#484）](../development/PURE_REFERENCE_AI_DESIGN.md)、[設計書の目次](../README.md)

## 要約

地下鉄言霊線は、飛車を自陣最下段へ降ろし（降下）、最下段を横に走り（転線）、行き先の筋から敵陣へ出る（攻撃）構造を専門にする公式AIです。局面から Subway Territory（地下鉄飛車の特徴量）と Railway State（進行段階）を作り、飛車の移動を升と辺の Track Graph にして、行き先ごとの路線を RouteScore で並べます。路線の加点は、材料の評価で最善から安全床の内側にある手にだけ与えます。合法手・終局・千日手は Core のみを使い、時間切れや予算切れでも合法手を返します。

## 実装ファイル

| 役割                            | ファイル                                                                                                  |
| ----------------------------- | ----------------------------------------------------------------------------------------------------- |
| 特徴量・状態・区分・行き先の弱点（Territory）   | `tools/subway_rook/include/kadoka/subway/territory.hpp`、`tools/subway_rook/src/territory.cpp`         |
| Track Graph・Route Planner（路線） | `tools/subway_rook/include/kadoka/subway/route_planner.hpp`、`tools/subway_rook/src/route_planner.cpp` |
| Engine・安全床・Registry 個体        | `tools/subway_rook/include/kadoka/subway/subway_engine.hpp`、`tools/subway_rook/src/subway_engine.cpp` |
| リーグ対局ハーネス                     | `tools/subway_rook/include/kadoka/subway/subway_league.hpp`、`tools/subway_rook/src/subway_league.cpp` |
| Descendant の保存項目              | `tools/subway_rook/include/kadoka/subway/descendant.hpp`、`tools/subway_rook/src/descendant.cpp`       |
| Anti-Subway の対策の値と静的検出        | `tools/subway_rook/include/kadoka/subway/anti_subway.hpp`、`tools/subway_rook/src/anti_subway.cpp`     |
| Rerouting の判断（続ける・転線・捨てる）     | `tools/subway_rook/include/kadoka/subway/reroute.hpp`、`tools/subway_rook/src/reroute.cpp`             |
| 単体試験                          | `tests/subway_rook_test.cpp`（ctest 名 `kadoka_subway_rook_test`）                                       |
| 対局試験                          | `tests/subway_rook_match_test.cpp`（ctest 名 `kadoka_subway_rook_match_test`）                           |

CMake は `kadoka_shogi_subway_rook`（純粋な特徴量・路線・Engine）と `kadoka_shogi_subway_rook_league`（Registry と対局）の2ライブラリです。

## 特徴量と状態

- Subway Territory（`TerritoryFeatures`）: 飛車の升、最下段までの段数、地下か、降下路が空いているか、最下段で左右に進める升数（到達幅）、最下段の自駒数、敵陣にいるか、SubwayRookAffinity（整数。地下100 + 降下路50 + 到達幅×20（上限4）- 自駒10×数）を持ちます。
- Railway State: `StationBuilding`（降下路が塞がれている）、`Descending`、`Underground`、`Transfer`、`TerminalApproach`、`SurfaceAttack`、`BlockedLine`（横へ進めない）、`Rerouting`、`Descendant`、`Outside`（飛車が無い）の10値です。局面だけで決まる値は `classify_railway_state` で決め、転線・接近・迂回は探索の文脈（`RouteProgress`）で与えます。
- 行き先の弱点（Destination Weakness）: 行き先の筋 ±1 の3×3の範囲で、敵駒が相手陣の3段に何個あるかを数えます。`weakness = 2×max(0, 6 − defense) + 端筋なら2` とします（初期値 #338）。

## Track Graph と Route Planner

- Track Graph（`build_track_graph`）: 先頭は飛車の現在地です。最下段でなければ、同じ筋の最下段へ降下する節を1つ作ります（最下段が自駒なら作りません。降下路の駒数は `preparation` に入れます）。最下段の基点から左右へ、空の升を進んで最初の駒で止まります（敵駒は取り込みの節として入れて止まります）。辺は1手の飛車の移動です。
- 路線（`RookRoute`）: 最下段の各節を行き先とし、1つの筋につき1本作ります。`route_score = 1×薄さ + 2×到達升数 + 1×|筋−5| − 10×手数 − 10×遮断の危険` を計算し、高い順、同点は筋の小さい順に並べます（重みは初期値 #338）。
- 遮断の危険: 降下路の駒数×2 + 行き先の筋 ±1 の最下段から敵陣3段にある敵駒数（初期値 #338）。
- 出口: 行き先から敵陣方向へ1手で出られる（空か敵駒）かを `surface_exit` に入れます。

## Rerouting の判断

`choose_reroute` は、路線の列（良い順）、現在の行き先の筋（0 は行き先が無いこと）、相手に塞がれた行き先の筋の列から、次の1手の判断を返します（盤面は読みません）。

1. 現在の行き先が塞がれておらず、その筋の路線があれば `Keep` にし、その路線を選びます。
2. それ以外は、塞がれていない最初の路線（現在の行き先とは別の筋）へ `Switch` します。
3. 通れる路線が無ければ `Abandon` にし、路線の番号は `kNoRouteIndex` にします。地下鉄を捨てて材料評価で指す扱いになります。
4. 筋が 1〜9 の外なら `std::invalid_argument` を投げます。

既定値（重みや閾値）は持ちません。反対向きへの転線と、攻撃を遅らせる判断は v1 では入れていません（#338 未決）。

## Engine と安全床

`SubwayEngine` は次の順に根手を選びます。

1. 合法手を生成します。無ければ詰みを返します。
2. 各根手を固定深さ（既定2）の minimax で材料評価します（`alpha_beta::MaterialEvaluator` 固定）。ノード上限と時間上限を超えたら、その根手は捨てて止めます。
3. 安全床: 最善の材料評価から `safety_margin_cp`（既定150。初期値 #338）以上下回る手は選びません。
4. 安全床の内側の手だけに加点を足します。加点は、指した後の局面の最良路線の `route_score / 10`（上限100）と、統合版だけ `affinity / 10`（上限50）の和です（初期値 #338）。路線が無い（飛車が無い、または降下路が自駒で塞がれる）時は路線の加点を0にし、地下鉄を捨てて材料評価だけで選びます。
5. 評価が1つも終わらなければ、合法手の先頭を返します（合法 fallback）。

加点の上限は安全床より小さいため、加点だけで明確な駒損を選ぶことはありません（ただし安全床の幅の内側の小さな損は、加点で逆転し得ます）。

## Descendant の保存項目と Anti-Subway の静的検出

- Descendant（`DescendantRecord`）: 地下鉄由来の局面の保存項目です。迂回回数は `count_reroutes` で履歴から数えます。`subway_origin`、路線の地下の段（`underground_rank`）と行き先の筋（`destination_file`）の組を route_id とし、`surface_exit`、`reroute_count`（0 以上）、データ区分（`bucket_for_state` の結果）を持ちます。`make_descendant_record` が路線と進行段階から作り、不正な迂回回数や筋（1〜9 の外）は `std::invalid_argument` で拒否します。`format_descendant_record` は `subway_origin=true;route=9-7;surface_exit=false;reroute_count=0` の形の1行にします。`save_descendant_records` は保存項目の並びを、全件の検査のあとで1件1行に書き出します（不正な件があれば何も書きません。区分は行に含めません）。
- Anti-Subway（`AntiSubwayTactic`）: 相手の対策の7種（Issue #338 の 10 節）を値として持ちます。特徴量から静的に検出できるのは `BlockBottomRank`（地下に無く降下路が塞がれている）と `RestrictLateral`（地下にあり横の到達幅が1以下）の2つだけです。`detect_static_anti_subway` がこの2つを列挙し、区分は `AntiSubway` にします。
- 未実装（依存: 対局評価・学習。#338）: 残りの5種（PunishTempo・KingSideFirst・IsolateRook・FakeWeakness・PreemptTransfer）は探索で見つけるため未実装です。対策を探す敵の集団、発見した対策の hard dataset への追加、descendant データの生成（対局からの収集）も未実装です。`reroute_count` は `count_reroutes`（進行段階の履歴で Rerouting へ入った回数）で数えた値を呼び出し側が与えます（Engine はまだ履歴を集めません。#338）。

## 版（Reference）

| 登録 ID                          | 版                            | 状態                         |
| ------------------------------ | ---------------------------- | -------------------------- |
| `pure_subway_territory_v1`     | 統合版（路線の加点 + Territory の親和性）  | 実装済み                       |
| `pure_subway_route_planner_v1` | Route Planner だけの版（親和性を使わない） | 実装済み                       |
| `pure_subway_rook_book_v1`     | Book だけの版                    | 未実装（定跡の地下鉄棋譜データが無いため。#338） |

## 退けた案

- 路線を定跡の手順として固定する案: 手順一致に寄り、定跡から外れた局面で通常の AI に戻る問題が残るため退けました。路線は局面の特徴量から毎回作ります。
- 路線の加点を材料評価と同じ重みで足す案: 地下鉄化のために駒損を許すことになるため退けました。加点は安全床の内側に限りました。
- 路線を毎手の探索木の中で作り直す案: 探索量が増え、予算の中で安定しないため退けました。根手ごとに、指した後の局面で1回だけ作ります。
- Rerouting で、塞がれた行き先から反対向きへ転線する案: 反対向きの路線は plan_routes の並びに含まれないため、v1 では退けました。転線先は良い順の路線から選びます。
- 王の安全性のコストを RouteScore に入れる案: 王の危険は、材料評価の深さ2の探索と安全床で扱えるため、v1 では重みに入れていません（`RouteWeights` の補足を参照）。

## 完了条件の達成状況（Issue #338）

| 完了条件                        | 状況        | 根拠・理由                                                                                                                                       |
| --------------------------- | --------- | ------------------------------------------------------------------------------------------------------------------------------------------- |
| Subway Territory schema     | 達成        | `TerritoryFeatures`、`extract_territory`                                                                                                     |
| Railway State               | 達成（文脈つき）  | `RailwayState`、`classify_railway_state`。Transfer・TerminalApproach・Rerouting は探索の文脈を要する                                                      |
| Route Planner               | 達成        | `plan_routes`                                                                                                                               |
| track graph                 | 達成        | `TrackGraph`、`build_track_graph`                                                                                                            |
| Destination Weakness Model  | 達成（初期の重み） | `destination_weakness`。重みは #338                                                                                                             |
| Rerouting                   | 部分        | 次の1手の判断（続ける・転線・捨てる）を `choose_reroute` で実装済み。履歴から迂回回数を数える `count_reroutes` も実装済み。Engine が探索の履歴を集めて Engine の選択に入れる部分は未実装（依存: Engine の履歴。#338） |
| Safety Floor                | 達成        | 安全床（`safety_margin_cp`）、合法 fallback、予算切れ時の合法手                                                                                               |
| Anti-Subway population      | 部分        | 遮断の危険の指標（`blockage_risk`）、対策の値（`AntiSubwayTactic`）と静的検出（2種）まで。対策を探す敵の集団と、発見した対策の hard dataset 追加は未実装（依存: 対局評価・学習。#338）                      |
| descendant dataset          | 部分        | 区分の対応（`bucket_for_state`）と保存項目（`DescendantRecord`、1行の形式）、1件1行の書き出し（`save_descendant_records`）まで。データの生成は未実装（依存: 対局評価・学習。#338）                |
| Pure/Reference              | 部分        | 統合版と Route Planner 版を登録・対局。Book 版は未実装（定跡データ待ち。#338）                                                                                         |
| #323 integration            | 未達        | #323（GUI）が外部依存。GUI への表示は作っていない                                                                                                              |
| #337 とのspecialist benchmark | 未達        | #337（たつまき）の実装がこのブランチの main に無いため、比較対象を作れない                                                                                                  |

## 検証

- `ctest -R kadoka_subway_rook`: `kadoka_subway_rook_test` と `kadoka_subway_rook_match_test` が通ります。
- 単体試験は、初期局面（降下路が塞がれた飛車）、地下の飛車（到達幅3、親和性200）、降下路の整理（駒数1）、横に進めない飛車（BlockedLine）、敵陣の飛車（SurfaceAttack）、飛車が無い（Outside）、行き先の弱点（相手玉の筋10、端の筋14）、合法 fallback（ノード上限1）、版ごとの登録 ID、Descendant の保存項目（形式と不正値の拒否）、保存項目の1件1行の書き出し（不正な件があれば何も書かないこと）、Anti-Subway の静的検出（降下路の封鎖と横移動の制限）、迂回回数の数え方（`count_reroutes`）、Rerouting の判断（続ける・転線・捨てる、不正な筋の拒否）を確かめます。
- 対局試験は、統合版と Route Planner 版、統合版と同じ材料評価の αβ 基準の対局で、不正手が0、手数が正、固定計画の再現を確かめます。

## 未解決

- 初期値（重み、加点の上限、安全床の幅、既定のノード上限 200000）はすべて #338 です。対局試験の結果で決めます。
- #323（GUI の表示）と #337（たつまきとの比較）は外部依存のため未実装です。
- Book 版は未実装です（依存: 地下鉄の定跡棋譜データ）。
- Anti-Subway population の探索部分と descendant dataset の生成は未実装です（依存: 対局評価・学習。#338）。

## 仕様不足（#338）

次の項目は、Issue #338 の本文だけでは仕様が決まらないため、推測で実装していません。決まるまで v1 の対象外とします。

- Engine の探索履歴から Rerouting を判定する方法: 履歴の保存単位（局面ごと・経路ごと）と、`choose_reroute` の結果を根手の加点へどう入れるかが未定です。現状は `count_reroutes` を呼び出し側が与えるだけです。
- 反対向きへの転線と、攻撃を遅らせる判断: Issue の 9 節（BLOCKED_LINE → reverse direction? / delay surface attack?）は「？」付きで、採否の基準がありません。
- Anti-Subway の残り5種（PunishTempo・KingSideFirst・IsolateRook・FakeWeakness・PreemptTransfer）の検出方法: 探索でどの手を対策とみなすかの閾値が未定です。
- Anti-Subway population（対策を探す敵の集団）と hard dataset への追加の方法: 対局評価と学習の仕様（#338 の 10 節、16 節の Phase 3）が無いため、着手できません。
- descendant dataset の生成: 対局からどの局面を集めるか、保存先と件数の上限が未定です。
- Book 版（`pure_subway_rook_book_v1`）: 地下鉄飛車の定跡棋譜データの取得元と形式が未定です。
- #323 の GUI 連携: #323 の表示仕様が本 Issue から確定できません。
- #337 との specialist benchmark: #337 の実装が main に無いため、比較対象を作れません。
- 初期値（重み・加点の上限・安全床の幅・ノード上限）: #338 の「初期値は設定化」に従い、対局試験の結果で決める必要があります。実測前の値は仮の値です。
