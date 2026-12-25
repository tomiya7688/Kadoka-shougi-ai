# 大工の血税 攻撃路 v1

- 目的: 相手玉を目的地、盤面を通行コスト付きグラフとして扱い、工事費（障害物・駒損・交換・危険・手数）の合計が最小の攻撃路を求める仕様を定めます。
- 状態: v1 仕様（部品と Core 接続の入口を実装。対局への組み込み・画面の道路 overlay（#323）・AI Pool への登録は後続単位）
- 最終確認日: 2026-12-25
- 関連 Issue: [#377](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/377)

## 要約

攻撃路は、升を節点とする有向グラフ（`AttackGraph`）の上で求めます。辺の重みは工事費の合計から成りなどの減額を引いた非負の値で、Dijkstra 法（多元供給元）で最小費用を求めます。目標は玉の `GoalSet`（玉・王手・逃げ道の支配・網の入口）で、目標ごとの費用補正を加えて最小を選びます。k 最短路（Yen の方法）で代替路を、最大の辺でボトルネックを、盤面変化後の再計画（切替費用つき）で工事現場の変更を扱います。Core の局面からは盤面（`CorridorBoard`）を作り、攻撃路の最初の辺を合法手で検証します。

## 境界

| 境界                     | 役割                      | v1 の実装                                      |
| ---------------------- | ----------------------- | ------------------------------------------- |
| `AttackGraph`          | 節点と非負の重みつき有向辺を保持する      | `add_node` / `add_edge`（費用を検査）              |
| `build_piece_graph`    | 駒種の動きから辺を張る             | 飛・角・香・桂・歩・銀・金・玉・馬・竜の9x9盤面の topology         |
| `plan_route`           | 供給元から GoalSet までの最小費用の路 | 多元 Dijkstra（補助の起点・終点）                       |
| `find_bottleneck`      | 路の中で最も高い局所工事費の辺         | 辺の重みの最大（同点は手前）                              |
| `k_shortest_routes`    | 相異な k 本の代替路             | Yen の方法（供給元の重複は除いてから補助の起点へ辺を張る）             |
| `replan_route`         | 盤面変化後の再計画               | 既存路の再評価と切替費用の比較                             |
| `evaluate_route_gains` | 候補手ごとの RouteGain        | 指す前後の費用の差                                   |
| `BloodTaxLedger`       | 計画費用と実際の支払いの記録          | 種類別の支払いと差                                   |
| `core_bridge`          | Core の `Position` との接続  | 盤面変換・攻撃駒の選択・合法手による検証・RouteGain の合法手接続・王手の目標 |
| `BloodTaxRecorder`     | 対局中の手の自動記録の入口           | 手数（Move）と駒損（Sacrifice）を各手で記録                |
| `benchmark`            | ベンチマークの集計               | Rating の差・planned vs paid・ON と OFF の比較・到達率  |
| `pure_registry`        | Pure / Reference 技法の登録  | #317 の6件の識別子と実装の入口                          |

## Core 接続（`core_bridge`）

- `corridor_board_from_position`: Core の局面を攻撃側から見た盤面にする。升の番号は Core と同じ `段 * 9 + 筋`（0始まり）。自駒・相手駒を占有に分け、相手の利きがある升へ危険費用を置き、相手駒の升へ除去費用を置く。
- `plan_piece_route`: 1種類の攻撃駒について最小費用の路を求める。`PieceRoute.drop_piece` は、路の供給元が打ち込み（盤外の補助節点）の時だけ駒種を入れ、盤上の駒からの路では nullopt にします。
- `plan_position_route`: 攻撃駒の種類ごと（盤上の同種の駒と、持駒の打ち込み）に最小費用の路を求め、最も安い路を選ぶ。玉の GoalSet は相手玉の升（費用0）と、玉の周りの盤内の升（逃げ道の支配、`escape_control_cost`）。`check_goal_cost` を指定した時だけ、玉へ1手で届く升（王手、`Check`）を目標に加えます（既定は指定なし）。
- `first_legal_step`: 路の最初の辺（供給元から次の升、または打ち込み）が `generate_legal_moves` の手に一致するかを確かめる。路は計画の仮説なので、合法手列としては扱わない。
- `evaluate_legal_move_gains`: 手番側の合法手を生成し、指す前後の総工事費の差（RouteGain）を求め、最良の候補を選ぶ。路が無い時は `unreachable_cost` を代用する。
- `BloodTaxRecorder::on_ply`: 各手について、手番が攻撃側なら手数費用を払い、手の前後で攻撃側の駒の価値（盤上と持駒）が減った分を駒損として払う。

## 工事費

辺の費用は次の項の合計から `benefit`（成り・支援による減額）を引き、0 未満は 0 に切り上げます。Dijkstra に負の辺は渡しません。

- move（手数）、obstacle_removal（相手駒の除去）、exchange（交換）、sacrifice（駒を捨てる費用）、danger（利きの危険）、tempo（完成までの時間）、congestion（自駒の渋滞）、uncertainty（不確実性）

障害物の除去費用は、取る・どかす・迂回・犠牲で突破の4案の最小を使います（`obstacle_removal_cost`）。既定値は ObstacleOptions の既定の0のままです（既定の除去費用は0）。

`BridgeOptions` の既定値（新規）: 手数 1.0、打ち込み 1.0、危険 1.0、逃げ道の支配 1.0、到達不能の代用費用 1000.0。

駒の価値（`material_value`、損得の記録に使う既定値）: 歩1、香3、桂3、銀5、金6（成駒も6）、角8、飛10、馬10、竜12、玉0。

## 駒の動き

- 飛・角・香は、空いている升を次の駒まで滑ります。自駒の升には入れず、相手駒の升では除去費用を加えて止まります。
- 桂は前方の2つの跳び先だけを持ち、途中の駒を無視します。歩は前方1歩です。
- 銀・金・玉は、先手視点の周囲の1歩です。成駒の と・成香・成桂・成銀は金と同じ動きです。
- 馬は角の滑りと縦横1歩、竜は飛の滑りと斜め1歩です。
- 先手は段が小さい方、後手は大きい方へ前進します。
- 持駒の打ち込みは、補助の供給元（`add_drop_source`）から空の升へ辺として表します。辺の費用は打ち込み費用に、入る升の危険費用（相手の利きがある升ならその危険費用）を加えたものです。盤上の辺の危険費用と揃えています。

## 再計画と切替

盤面が変わるたびに、既存の路を新しいグラフで再評価（`refresh_route`）します。路が途切れていれば変えます。残せる場合でも、最小費用の路より `route_switch_cost` を超えて高ければ変えます。`route_switch_cost` には既定値を置かず、呼び出し側が指定します。

## ベンチマーク（`benchmark`）

- `summarize_benchmark`: 攻撃路 ON と OFF の対局（`BenchmarkGame`）を集計します。ON の平均結果から Elo 式の Rating の差（`-400 log10(1/p - 1)`、結果は 0.001 から 0.999 に丸める）を求めます。
- planned vs paid: ON の計画費用の合計と支払いの合計、その差、比（計画が0なら0）を求めます。
- OFF 比較: OFF の平均結果と、ON との差を求めます。到達率（玉の GoalSet に到達した ON の対局の割合）と、工事現場の変更回数も求めます。

## Pure / Reference 登録（#317）

`pure_registry` に、#317 の6件を識別子と実装の入口つきで登録します。

- `pure_attack_graph_v1`（`build_piece_graph`）、`pure_dijkstra_attack_route_v1`（`plan_route`）、`pure_multisource_attack_route_v1`（`multi_source_dijkstra`）、`pure_obstacle_cost_v1`（`obstacle_removal_cost`）、`pure_route_gain_selector_v1`（`select_best_route_gain`）、`pure_k_shortest_attack_routes_v1`（`k_shortest_routes`）

AI Pool / League への個体登録（`ParticipantRegistry`）は、#317 の manifest と provenance の仕様が未実装のため後続単位です。

## 未実装（後続）

- 対局のループへの組み込み（`BloodTaxRecorder` を対局の各手に接続する処理）。この版は入口のみ。
- GoalSet の網の入口（NetEntry）の生成。仕様不足（#377）の節を参照。
- 相手駒の除去費用の決め方（既定値は0）。値の決め方は呼び出し側の設定に残す。
- #323 の道路 overlay（UI）。
- `ParticipantRegistry` への Pure / Reference の登録（#317 本体）。
- 学習・評価の重みの調整（この版は決定的な工事費だけを扱う）。

## 仕様不足（#377）

- 王手の目標の費用補正（`check_goal_cost`）の既定値: 仕様に値が無いため既定値を置かず、指定が無い時は王手の目標を作りません。値は呼び出し側が決めます。
- 網の入口（NetEntry）の定義: 「詰みの網の入口」の升の条件が仕様に無いため、生成は未実装です。条件と補正費用の定めが必要です。
- 王手の目標の妥当性: 打ち歩詰め・二歩は扱いません。依存: 合法手による王手の検証（Core の合法手生成と詰み判定）。
- 対局のループへの組み込み（`BloodTaxRecorder` の接続）。依存: 対局ループの実装（別 Issue）。
- #323 の道路 overlay（UI）。依存: #323。
- `ParticipantRegistry` への登録。依存: #317 の manifest と provenance の仕様。
- ベンチマークの実対局の実行。依存: 対局の実行基盤（ON と OFF の対局）。
