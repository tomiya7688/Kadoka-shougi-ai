# 地下鉄言霊線 v1（Issue #338）

- 目的: 地下鉄飛車の「降下→横移動→敵陣への出口」という路線構造を、局面の特徴量と升の graph で扱う公式AIの仕様と実装状況を示します。
- 状態: v1 実装済み（他 Issue へ繋ぐ接続だけ未接続です。下の「完了条件の達成状況」を正本とします）
- 最終確認日: 2026-12-31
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
| Descendant の保存項目 | `tools/subway_rook/include/kadoka/subway/descendant.hpp`、`tools/subway_rook/src/descendant.cpp` |
| Anti-Subway の対策の値と静的検出 | `tools/subway_rook/include/kadoka/subway/anti_subway.hpp`、`tools/subway_rook/src/anti_subway.cpp` |
| 単体試験 | `tests/subway_rook_test.cpp`（ctest 名 `kadoka_subway_rook_test`） |
| 対局試験 | `tests/subway_rook_match_test.cpp`（ctest 名 `kadoka_subway_rook_match_test`） |

追加の実装ファイルは次のとおりです（いずれも `tools/subway_rook/` の下です）。

| 役割 | ファイル |
| --- | --- |
| 安全床つきの根手選択（全 Engine で共有） | `include/kadoka/subway/root_search.hpp`、`src/root_search.cpp` |
| 迂回・放棄の履歴判断 | `include/kadoka/subway/route_tracker.hpp`、`src/route_tracker.cpp` |
| サンプル（descendant・hard 例）と保存形式 | `include/kadoka/subway/subway_dataset.hpp`、`src/subway_dataset.cpp` |
| 1局の詳細と JSON | `include/kadoka/subway/subway_detail.hpp`、`src/subway_detail.cpp` |
| Book 版 | `include/kadoka/subway/subway_book.hpp`、`src/subway_book.cpp` |
| 先後入れ替えのベンチマーク | `include/kadoka/subway/subway_benchmark.hpp`、`src/subway_benchmark.cpp` |
| 追加の試験 | `tests/subway_rook_extension_test.cpp`（ctest 名 `kadoka_subway_rook_extension_test`） |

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

## Engine と安全床

`SubwayEngine` は次の順に根手を選びます。

1. 合法手を生成します。無ければ詰みを返します。
2. 各根手を固定深さ（既定2）の minimax で材料評価します（`alpha_beta::MaterialEvaluator` 固定）。ノード上限と時間上限を超えたら、その根手は捨てて止めます。
3. 安全床: 最善の材料評価から `safety_margin_cp`（既定150。初期値 #338）以上下回る手は選びません。
4. 安全床の内側の手だけに加点を足します。加点は、指した後の局面の最良路線の `route_score / 10`（上限100）と、統合版だけ `affinity / 10`（上限50）の和です（初期値 #338）。路線が無い（飛車が無い、または降下路が自駒で塞がれる）時は路線の加点を0にし、地下鉄を捨てて材料評価だけで選びます。
5. 評価が1つも終わらなければ、合法手の先頭を返します（合法 fallback）。

加点の上限は安全床より小さいため、加点だけで明確な駒損を選ぶことはありません（ただし安全床の幅の内側の小さな損は、加点で逆転し得ます）。

## Descendant の保存項目と Anti-Subway の静的検出

- Descendant（`DescendantRecord`）: 地下鉄由来の局面の保存項目です。`subway_origin`、路線の地下の段（`underground_rank`）と行き先の筋（`destination_file`）の組を route_id とし、`surface_exit`、`reroute_count`（0 以上）、データ区分（`bucket_for_state` の結果）を持ちます。`make_descendant_record` が路線と進行段階から作り、不正な迂回回数や筋（1〜9 の外）は `std::invalid_argument` で拒否します。`format_descendant_record` は `subway_origin=true;route=9-7;surface_exit=false;reroute_count=0` の形の1行にします。
- Anti-Subway（`AntiSubwayTactic`）: 相手の対策の7種（Issue #338 の 10 節）を値として持ちます。特徴量から静的に検出できるのは `BlockBottomRank`（地下に無く降下路が塞がれている）と `RestrictLateral`（地下にあり横の到達幅が1以下）の2つだけです。`detect_static_anti_subway` がこの2つを列挙し、区分は `AntiSubway` にします。

## Rerouting（`RouteTracker`）

対局の局面を順に観測して判断します。

- 行き先は使える間は変えません。
- 使えなくなった時は、最下段で道を塞いだ駒を記録し、RouteScore が最も高い別の行き先へ移ります。横の向きが逆になったかと、`reroute_count` も記録します。
- 地下にいる飛車の今の筋は、保持している行き先でなければ転線先に数えません。
- 出口のある路線が無い時は `attack_delayed`（地上への攻撃を遅らせる）にします。
- 路線が無い観測が3回続いたら放棄にします（初期値 #338）。
- 敵陣へ出た飛車が敵陣を出たり、成ったり取られたりした後は Descendant にします。

Engine は状態を持たず、毎手その局面の路線を作り直します。履歴は対局の手順から `RouteTracker` で求めます。

## Anti-Subway の集団

`AntiSubwayEngine` は7種の対策を1種ずつ指します。材料評価の安全床（150。初期値 #338）の内側で、対策の加点（0〜100。初期値 #338）が最大の手を選びます。

| 対策 | 加点の基準 |
| --- | --- |
| BlockBottomRank | 相手の飛車が地下に無く、降下路が塞がれている |
| RestrictLateral | 相手の横の到達幅が小さい |
| PunishTempo | 相手の最良路線の手数が長い、または路線が無い |
| KingSideFirst | 相手玉の周り3升の自駒が多い |
| IsolateRook | 地下の飛車の周りの味方が少ない |
| FakeWeakness | 守りの持ち駒があり、相手の行き先が薄く見える |
| PreemptTransfer | 相手の行き先の守りが厚い |

対策の強さは対局結果でまだ評価していません（#338）。

## サンプルと詳細

- `collect_subway_samples` は局面ごとに区分、由来、路線、迂回回数を持つサンプルを作り、`serialize_subway_samples` と `parse_subway_samples` でタブ区切り1行の形式を往復します。出どころが AntiSubway の時は、塞がれた・迂回した・放棄した局面を `ANTI_SUBWAY`（hard 例）にします。Descendant の区分は置き換えません。
- `subway_detail_json` は採用、状態の時系列、路線図、飛車の経路、行き先の分布、遮断と迂回を JSON にします。#323 の GUI への接続は未接続です。
- `run_subway_benchmark` は任意の相手と先後を入れ替えて対局し、勝敗、採用、出撃、放棄、遮断、迂回の局数とサンプルを返します。#337 の Engine は相手の引数に渡します（未接続）。

## 版（Reference）

| 登録 ID | 版 | 状態 |
| --- | --- | --- |
| `pure_subway_territory_v1` | 統合版（路線の加点 + Territory の親和性） | 実装済み |
| `pure_subway_route_planner_v1` | Route Planner だけの版（親和性を使わない） | 実装済み |
| `pure_subway_rook_book_v1` | Book だけの版（手書きの基本手順。外れたら材料評価） | 実装済み |

## 退けた案

- Engine が `RouteTracker` の履歴を持つ案: 同じ局面で手が変わり、対局をまたぐ初期化も必要になるため退けました。
- 対策の相手を学習型にする案: 学習データがまだ無いため退け、規則で加点する7種にしました。
- Book を外部の棋譜から作る案: 棋譜データが無いため退け、手書きの手順を仮の値としました。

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
| Destination Weakness Model | 達成（初期の重み） | `destination_weakness`。重みは #338 |
| Rerouting | 達成 | `RouteTracker`（塞いだ駒の特定、別の行き先、向きの反転、攻撃の延期、放棄） |
| Safety Floor | 達成 | 安全床（`safety_margin_cp`）、合法 fallback、予算切れ時の合法手 |
| Anti-Subway population | 達成 | `AntiSubwayEngine` の7種、`run_subway_benchmark` と hard 例の区分 |
| descendant dataset | 達成 | `collect_subway_samples`、`serialize_subway_samples`、`parse_subway_samples` |
| Pure/Reference | 達成（Book は仮の手順） | Territory・Route Planner・Book の3版。Book は棋譜データではない手書きの手順（#338） |
| #323 integration | 接続のみ未接続 | `subway_detail_json` まで実装。GUI への表示は #323 に依存 |
| #337 とのspecialist benchmark | 接続のみ未接続 | `run_subway_benchmark` まで実装。#337 の Engine はこのブランチの main に無い |

## 検証

- `ctest -R kadoka_subway_rook`: `kadoka_subway_rook_test`、`kadoka_subway_rook_match_test`、`kadoka_subway_rook_extension_test` の3件が通ります。
- 追加の試験は、迂回と放棄、Descendant の区分、Book 版が先後とも地下鉄を作ること、詳細の JSON、7種の対策との対局（不正手0）、保存形式の往復と不正値の拒否を確かめます。
- 単体試験は、初期局面（降下路が塞がれた飛車）、地下の飛車（到達幅3、親和性200）、降下路の整理（駒数1）、横に進めない飛車（BlockedLine）、敵陣の飛車（SurfaceAttack）、飛車が無い（Outside）、行き先の弱点（相手玉の筋10、端の筋14）、合法 fallback（ノード上限1）、版ごとの登録 ID、Descendant の保存項目（形式と不正値の拒否）、Anti-Subway の静的検出（降下路の封鎖と横移動の制限）を確かめます。
- 対局試験は、統合版と Route Planner 版、統合版と同じ材料評価の αβ 基準の対局で、不正手が0、手数が正、固定計画の再現を確かめます。

## 未解決

- 初期値（重み、加点の上限、安全床の幅、既定のノード上限 200000）はすべて #338 です。対局試験の結果で決めます。
- #323（GUI の表示）と #337（たつまきとの比較）の接続は外部依存のため未接続です。
- Book 版の手順は手書きです。定跡の棋譜データが得られたら置き換えます（#338）。
- 学習（#338 の 16 節）と、学習していない固定条件での改善判定は行っていません。
