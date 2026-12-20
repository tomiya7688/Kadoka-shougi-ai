# 地下鉄言霊線 v1（Issue #338）

- 目的: 地下鉄飛車の「降下→横移動→敵陣への出口」という路線構造を、局面の特徴量と升の graph で扱う公式AIの仕様と実装状況を示します。
- 状態: v1 実装中（完了条件のうち一部は外部依存のため未実装。下の「完了条件の達成状況」を正本とします）
- 最終確認日: 2026-12-20
- 関連: [Pure 参照 AI 設計](../development/PURE_REFERENCE_AI_DESIGN.md)、[Simulated Annealing の名前なし手法（#484）](../development/PURE_REFERENCE_AI_DESIGN.md)、[設計書の目次](../README.md)

## 要約

地下鉄言霊線は、飛車を自陣最下段へ降ろし（降下）、最下段を横に走り（転線）、行き先の筋から敵陣へ出る（攻撃）構造を専門にする公式AIです。局面から Subway Territory（地下鉄飛車の特徴量）と Railway State（進行段階）を作り、飛車の移動を升と辺の Track Graph にして、行き先ごとの路線を RouteScore で並べます。路線の加点は、材料の評価で最善から安全床の内側にある手にだけ与えます。合法手・終局・千日手は Core のみを使い、時間切れや予算切れでも合法手を返します。

## 実装ファイル

| 役割 | ファイル |
| --- | --- |
| 特徴量・状態・区分・行き先の弱点（Territory） | `tools/subway_rook/include/kadoka/subway/territory.hpp`、`tools/subway_rook/src/territory.cpp` |
| Track Graph・Route Planner（路線） | `tools/subway_rook/include/kadoka/subway/route_planner.hpp`、`tools/subway_rook/src/route_planner.cpp` |
| Engine・安全床・Registry 個体 | `tools/subway_rook/include/kadoka/subway/subway_engine.hpp`、`tools/subway_rook/src/subway_engine.cpp` |
| リーグ対局ハーネス | `tools/subway_rook/include/kadoka/subway/subway_league.hpp`、`tools/subway_rook/src/subway_league.cpp` |
| 単体試験 | `tests/subway_rook_test.cpp`（ctest 名 `kadoka_subway_rook_test`） |
| 対局試験 | `tests/subway_rook_match_test.cpp`（ctest 名 `kadoka_subway_rook_match_test`） |

CMake は `kadoka_shogi_subway_rook`（純粋な特徴量・路線・Engine）と `kadoka_shogi_subway_rook_league`（Registry と対局）の2ライブラリです。

## 特徴量と状態

- Subway Territory（`TerritoryFeatures`）: 飛車の升、最下段までの段数、地下か、降下路が空いているか、最下段で左右に進める升数（到達幅）、最下段の自駒数、敵陣にいるか、SubwayRookAffinity（整数。地下100 + 降下路50 + 到達幅×20（上限4）- 自駒10×数）を持ちます。
- Railway State: `StationBuilding`（降下路が塞がれている）、`Descending`、`Underground`、`Transfer`、`TerminalApproach`、`SurfaceAttack`、`BlockedLine`（横へ進めない）、`Rerouting`、`Descendant`、`Outside`（飛車が無い）の10値です。局面だけで決まる値は `classify_railway_state` で決め、転線・接近・迂回は探索の文脈（`RouteProgress`）で与えます。
- 行き先の弱点（Destination Weakness）: 行き先の筋 ±1 の3×3の範囲で、敵駒が相手陣の3段に何個あるかを数えます。`weakness = 2×max(0, 6 − defense) + 端筋なら2` とします（仮の値 #338）。

## Track Graph と Route Planner

- Track Graph（`build_track_graph`）: 先頭は飛車の現在地です。最下段でなければ、同じ筋の最下段へ降下する節を1つ作ります（最下段が自駒なら作りません。降下路の駒数は `preparation` に入れます）。最下段の基点から左右へ、空の升を進んで最初の駒で止まります（敵駒は取り込みの節として入れて止まります）。辺は1手の飛車の移動です。
- 路線（`RookRoute`）: 最下段の各節を行き先とし、1つの筋につき1本作ります。`route_score = 1×薄さ + 2×到達升数 + 1×|筋−5| − 10×手数 − 10×遮断の危険` を計算し、高い順、同点は筋の小さい順に並べます（重みは仮の値 #338）。
- 遮断の危険: 降下路の駒数×2 + 行き先の筋 ±1 の最下段から敵陣3段にある敵駒数（仮の値 #338）。
- 出口: 行き先から敵陣方向へ1手で出られる（空か敵駒）かを `surface_exit` に入れます。

## Engine と安全床

`SubwayEngine` は次の順に根手を選びます。

1. 合法手を生成します。無ければ詰みを返します。
2. 各根手を固定深さ（既定2）の minimax で材料評価します（`alpha_beta::MaterialEvaluator` 固定）。ノード上限と時間上限を超えたら、その根手は捨てて止めます。
3. 安全床: 最善の材料評価から `safety_margin_cp`（既定150。仮の値 #338）以上下回る手は選びません。
4. 安全床の内側の手だけに加点を足します。加点は、指した後の局面の最良路線の `route_score / 10`（上限100）と、統合版だけ `affinity / 10`（上限50）の和です（仮の値 #338）。路線が無い（飛車が無い、または降下路が自駒で塞がれる）時は路線の加点を0にし、地下鉄を捨てて材料評価だけで選びます。
5. 評価が1つも終わらなければ、合法手の先頭を返します（合法 fallback）。

加点の上限は安全床より小さいため、加点だけで明確な駒損を選ぶことはありません（ただし安全床の幅の内側の小さな損は、加点で逆転し得ます）。

## 版（Reference）

| 登録 ID | 版 | 状態 |
| --- | --- | --- |
| `pure_subway_territory_v1` | 統合版（路線の加点 + Territory の親和性） | 実装済み |
| `pure_subway_route_planner_v1` | Route Planner だけの版（親和性を使わない） | 実装済み |
| `pure_subway_rook_book_v1` | Book だけの版 | 未実装（定跡の地下鉄棋譜データが無いため。#338） |

## 退けた案

- 路線を定跡の手順として固定する案: 手順一致に寄り、定跡から外れた局面で通常の AI に戻る問題が残るため退けました。路線は局面の特徴量から毎回作ります。
- 路線の加点を材料評価と同じ重みで足す案: 地下鉄化のために駒損を許すことになるため退けました。加点は安全床の内側に限りました。
- 路線を毎手の探索木の中で作り直す案: 探索量が増え、予算の中で安定しないため退けました。根手ごとに、指した後の局面で1回だけ作ります。
- 王の安全性のコストを RouteScore に入れる案: 王の危険は、材料評価の深さ2の探索と安全床で扱えるため、v1 では重みに入れていません（`RouteWeights` の補足を参照）。

## 完了条件の達成状況（Issue #338）

| 完了条件 | 状況 | 根拠・理由 |
| --- | --- | --- |
| Subway Territory schema | 達成 | `TerritoryFeatures`、`extract_territory` |
| Railway State | 達成（文脈つき） | `RailwayState`、`classify_railway_state`。Transfer・TerminalApproach・Rerouting は探索の文脈を要する |
| Route Planner | 達成 | `plan_routes` |
| track graph | 達成 | `TrackGraph`、`build_track_graph` |
| Destination Weakness Model | 達成（仮の重み） | `destination_weakness`。重みは #338 |
| Rerouting | 部分 | 路線が無い時は地下鉄を捨てて材料評価で指す。残りの路線の中で最良を選ぶ。履歴をまたぐ迂回回数（`reroute_count`）は v1 では持たない |
| Safety Floor | 達成 | 安全床（`safety_margin_cp`）、合法 fallback、予算切れ時の合法手 |
| Anti-Subway population | 未達 | 遮断の危険の指標（`blockage_risk`）までを実装。対策を探す敵の集団と、発見した対策の hard dataset 追加は未実装（#338） |
| descendant dataset | 部分 | 区分の対応（`bucket_for_state`）まで。データの生成と保存は未実装（#338） |
| Pure/Reference | 部分 | 統合版と Route Planner 版を登録・対局。Book 版は未実装（定跡データ待ち。#338） |
| #323 integration | 未達 | #323（GUI）が外部依存。GUI への表示は作っていない |
| #337 とのspecialist benchmark | 未達 | #337（たつまき）の実装がこのブランチの main に無いため、比較対象を作れない |

## 検証

- `ctest -R kadoka_subway_rook`: `kadoka_subway_rook_test` と `kadoka_subway_rook_match_test` が通ります。
- 単体試験は、初期局面（降下路が塞がれた飛車）、地下の飛車（到達幅3、親和性200）、降下路の整理（駒数1）、横に進めない飛車（BlockedLine）、敵陣の飛車（SurfaceAttack）、飛車が無い（Outside）、行き先の弱点（相手玉の筋10、端の筋14）、合法 fallback（ノード上限1）、版ごとの登録 ID を確かめます。
- 対局試験は、統合版と Route Planner 版、統合版と同じ材料評価の αβ 基準の対局で、不正手が0、手数が正、固定計画の再現を確かめます。

## 未解決

- 仮の値（重み、加点の上限、安全床の幅、既定のノード上限 200000）はすべて #338 です。対局試験の結果で決めます。
- #323（GUI の表示）と #337（たつまきとの比較）は外部依存のため未実装です。
- Book 版、Anti-Subway population、descendant dataset の生成は未実装です。
