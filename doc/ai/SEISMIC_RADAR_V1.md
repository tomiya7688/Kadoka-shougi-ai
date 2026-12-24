# 震度レーダー（#390）純粋部分 v1

- 目的: 盤面の構造を節点と依存辺で表し、固定の摂動（probe）の伝播から、揺れに弱い地点・断層線・震源・攻めと守りの利得・SeismicScore を求める純粋な計算を定義する
- 状態: v1 仕様（純粋部分は実装済み。telemetry の要約と 1 手分のキャッシュも純粋部分として実装済み。Core の局面から節点を作る adapter、探索への接続、学習、GUI、対局評価は未実装）
- 最終確認日: 2026-12-23
- 関連: [震度レーダーの Issue #390 の対応状況](../ai_catalog/ISSUES_428-357.md)、[逃げ恥 Courage ablation v1](FEAR_LAB_V1.md)（同じ桁の既定値の参照先）

## 要約

局所の構造グラフ（構造節点と支えの辺）を入力にして、固定の4種類の probe を各節点へ加えます。probe の損傷は、支えの辺を向きごとに深さ3まで伝わり、伝わった損傷の合計と局所の損傷から SeismicIntensity を求めます。震度から StabilityReserve、高震度の節点が連なる断層線、候補手ごとの攻めの利得（震源）・守りの利得・SeismicScore を作ります。Core の局面は変えず、節点の値だけを読みます。

## 対象と対象外

| 項目                                                             | 扱い                                                | 根拠                                           |
| -------------------------------------------------------------- | ------------------------------------------------- | -------------------------------------------- |
| StructuralNode・StructuralEdge・StructuralGraph                  | 実装                                                | Issue #390 の完了条件                             |
| 固定 ProbeSet（v0 の先頭4件）と向き別の伝播                                   | 実装                                                | Issue #390 の probe 規則と probes_per_square の上限 |
| SeismicResult・SeismicMap・FaultLine・SeismicAnalysis             | 実装                                                | Issue #390 の完了条件                             |
| Epicenter・AttackSeismicGain・ReinforcementGain・StabilityReserve | 実装（候補の効果は節点の集合で与える）                               | Issue #390 の完了条件                             |
| strength floor・SeismicScore・候補の選択                              | 実装                                                | Issue #390 の完了条件                             |
| 有界な伝播（深さ・断層線の列挙数・節点数）                                          | 実装                                                | Issue #390 の無限伝播の禁止                          |
| 合法手・局面から節点と候補の効果を作る adapter                                    | 未実装（依存: #217 Core の局面・合法手、探索）                     | 純粋部分は Core に依存させない方針                         |
| probe の KeySquareOccupation・MobilityReduction                  | 未実装（依存: Core の駒の可動域と玉の逃げ道の情報）                     | 合法手と可動域は Core の情報                            |
| TurnContext のキャッシュ（TurnSeismicCache）・telemetry の要約（SeismicTelemetry） | 実装（手の識別子は呼び出し側が与える）                               | Issue #390 の完了条件。Core の局面の識別子と探索への接続は未実装（依存: 探索の1手の文脈、#384 の telemetry 規約） |
| Pure / Reference（pure_seismic_probe_v1 など）                     | 未実装（依存: #317 の参照実装の規約と、上の adapter）                | 参照実装の突き合わせは adapter の後                       |
| GUI（震度の色・断層線の表示）・dataset・学習（FragilityPredictor など）             | 未実装（依存: #323 GUI、学習の dataset、#384 の物理実験は v0 の対象外） | Issue #390 の後続項目                             |
| 物理エンジン（#384）                                                   | 対象外（v0 の source of truth にしない）                    | Issue #390 の方針                               |

## 構成

- `tools/seismic_radar/include/kadoka/seismic/seismic_radar.hpp` と `src/seismic_radar.cpp`: 型と計算。
- `tests/seismic_radar_test.cpp`: 検証（CTest 名 `kadoka_seismic_radar_test`）。
- `CMakeLists.txt`: ライブラリ `kadoka_shogi_seismic_radar` とテストの追記のみ。

## 節点・辺・probe

- 節点（StructuralNode）: 識別子、構造の種類（SquareControl・Defender・Attacker・PinSupport・OpenLine・KingZoneCover・PieceMobility・EscapeSquare・MaterialSupport）、升（0以上80以下）、安定度 `stability`（[0,1]。1 は揺れに強い）。
- 辺（StructuralEdge）: 支え `support` から依存先 `dependent` へ、伝わりやすさ `coupling`（[0,1]）。両端は節点に存在し、同じ節点を結ばない。
- 節点は最大256件。識別子は一意。
- probe（ProbeKind）は次の4種で、この順に先頭から `probes_per_square`（1以上4以下）件を使います。

| probe            | 伝播の向き             | 意味（機械的な規則）           |
| ---------------- | ----------------- | -------------------- |
| ControlPressure  | 両方向（Both）         | 利きへの圧力。支えと依存先の両方へ伝える |
| DefenderRemoval  | 支えから依存先（Forward）  | 守りを外すと依存先が崩れる、という規則  |
| AttackerAddition | 依存先から支え（Backward） | 攻めを足すと支えへ負担が戻る、という規則 |
| LineOpenClose    | 両方向（Both）         | 筋の開閉。両方向へ伝える         |

## 計算

1. 局所の損傷 `local = probe_magnitude * (1 - 安定度)`。既定の `probe_magnitude` は 0.5 です。
2. 伝播: 深さ `propagation_depth`（既定 3）まで、各層で「前の層の伝わりの値 × coupling」の最大積を節点へ渡します。節点の損傷は `local * 伝わりの値 * (1 - 安定度)` です。
3. SeismicResult: 局所の損傷、他の節点の損傷の合計（propagated_damage）、増幅率 `(local + propagated) / local`（local が 0 なら 0）、損傷が `collapse_threshold`（既定 0.1）を超えた最も深い層（propagation_depth）、超えた節点の数（propagation_breadth）。
4. SeismicIntensity: 節点ごとに、probe の（局所 + 伝播）の平均。連続値のまま保持し、GUI の段階への変換はしません。
5. StabilityReserve = clamp(1 - SeismicIntensity, 0, 1)。揺れても評価が変わらない地点ほど大きくなります。
6. SeismicMap: 升ごとに、その升の節点の SeismicIntensity の最大を取り、降順（同点は升の昇順）で `important_squares`（既定 16）件を残します。
7. FaultLine: SeismicIntensity が `fault_threshold` 以上の節点を、支えから依存先の辺でたどる単純な経路（2節点以上、長さは `propagation_depth + 1` 節点まで）。スコアは経路上の SeismicIntensity の平均。列挙数は 4096 件で打ち切り、スコアの降順に `fault_lines_max` 件を残します。
8. 候補の効果（CandidateEffect）は、揺さぶる節点の集合（敵側）、補強する節点の集合と補強量（自陣側）、基礎評価（[-1,1]）で与えます。
   - AttackSeismicGain = 揺さぶった節点ごとの max(SeismicIntensity, その節点を含む断層線の最大スコア) の最大。その節点を Epicenter（同点は識別子の小さい方）とします。
   - ReinforcementGain = 補強する節点ごとの min(補強量, 1 - 安定度) × SeismicIntensity の合計。
   - SeismicScore = alpha × AttackSeismicGain + beta × ReinforcementGain + gamma × 基礎評価。
   - 基礎評価が `strength_floor`（既定 -0.5）未満の候補は選ばれません。
9. 選択: 下限を満たす候補のうち SeismicScore が最大のものを選びます（同点は入力の先の候補）。下限を満たす候補が無ければ nothing を返し、扱いは呼び出し側が決めます。

## 数値の根拠（仕様が未確定の値）

仕様が固まっていない数値は、同じ桁の既存の既定値に合わせ、以下の Issue 番号を各行に書きます（#390）。

| 値                  | 既定値  | 根拠                                              |
| ------------------ | ---- | ----------------------------------------------- |
| probe_magnitude    | 0.5  | fear_lab の既定の桁（catastrophe_threshold 0.5）に合わせた  |
| collapse_threshold | 0.1  | specialty の panic_controller の既定値 0.1 と同じ桁に合わせた |
| fault_threshold    | 0.1  | collapse_threshold と同じ桁に合わせた                    |
| fault_lines_max    | 8    | 根の候補数の上限（root_top_n 8）と同程度の桁に合わせた               |
| alpha・beta・gamma   | 1.0  | score_fusion の既定の重み 1.0 に合わせた                   |
| strength_floor     | -0.5 | 評価値の範囲 [-1,1] の半分に合わせた                          |

Issue 本文で値が決まっている項目（propagation_depth ≤ 3、important_squares ≤ 16、probes_per_square ≤ 4、root_top_n ≤ 8）は、その値を上限として扱います。

## telemetry と 1 手分のキャッシュ

- SeismicTelemetry（`summarize_telemetry`）: 節点ごとの probe の結果から、伝播の深さ・広がり・増幅率の最大と、震度の最大を求めます。節点が無ければ全て 0 です。断層線の数も含みます。出力先（探索の telemetry 規約 #384）は未実装です。
- TurnSeismicCache: 1 手の中で `analysis_for` を候補ごとに呼んでも、手の識別子と調整値（SeismicParams の既定の等値比較）が同じ間は解析を 1 回だけ作ります。手の識別子は呼び出し側が与えます。解析に失敗した時は、保持している内容を変えません。`compute_count` は実行回数で、キャッシュの効きを検査します。

## 有界性と失敗

- 伝播の深さは 1 以上 3 以下。断層線の列挙は 4096 件で止めます。節点は 256 件まで。無限の伝播はしません。
- 不正な入力（識別子の重複、辺の端点の欠落、自己ループ、範囲外の安定度・升・結合・補強量・基礎評価、節点数の超過、候補数が root_top_n を超える）は `std::invalid_argument` を投げます。未知の節点の参照は `std::out_of_range` を投げます。
- 候補の効果は盤面の局面を変えません。盤面の情報は節点の値としてだけ読みます。

## 検証

`kadoka_seismic_radar_test` で次を確認します。

- 固定 ProbeSet の順序と件数（0 と 5 は例外）。
- 支えの無い節点の局所の損傷（0.5）、安定度 1 の地盤が震度 0 になること。
- 直線グラフの向き別の伝播（震度 1.25）、深さ 1 の上限（震度 0.875）、同じ入力の再現性。
- 断層線の経路と平均スコア、降順、上限。SeismicMap の升の降順と上限。
- 候補の攻めの利得と震源、補強の式、基礎評価の下限、同点の選択、候補数の上限。
- 不正な入力の例外。
- telemetry の要約（安定度1は全て0、安定度0の直線は深さ・広がりが上限内、空のグラフは全て0）。
- 1 手分のキャッシュ（同じ手と調整値で再計算しない、手や調整値の変更で作り直す、clear の後は作り直す、失敗時に内容を保つ）。
