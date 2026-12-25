# 震度レーダー（#390）純粋部分 v1

- 目的: 盤面の構造を節点と依存辺で表し、固定の摂動（probe）の伝播から、揺れに弱い地点・断層線・震源・攻めと守りの利得・SeismicScore を求める純粋な計算を定義する
- 状態: v1 仕様（純粋部分は実装済み。telemetry の要約、1 手分のキャッシュ、Pure / Reference の参照式と断層の判定も純粋部分として実装済み。盤面の規則（節点と辺）、玉の probe の感度、Core の局面から作る盤面 adapter も実装済み。探索への接続、候補手の効果の作成、学習、GUI の描画、対局評価は未実装）
- 最終確認日: 2026-12-25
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
| 局面から節点を作る盤面 adapter（盤面の規則） | 実装（平手の局面の節点と玉の probe まで） | Core の盤面 API（is_square_attacked・generate_legal_moves）だけを使う。Core は改造しない（#390 の既定値） |
| 候補手の効果（CandidateEffect）を Core の着手から作る adapter | 未実装（依存: 探索の1手の文脈）                                | 候補の効果は呼び出し側が節点の集合で与える                       |
| probe の KeySquareOccupation・MobilityReduction                  | 感度の式を実装（ProbeSet の先頭4件には入れない）                     | 下の「玉の probe」。#390 の既定の定義                          |
| TurnContext のキャッシュ（TurnSeismicCache）・telemetry の要約（SeismicTelemetry） | 実装（手の識別子は呼び出し側が与える）                               | Issue #390 の完了条件。Core の局面の識別子と探索への接続は未実装（依存: 探索の1手の文脈、#384 の telemetry 規約） |
| Pure / Reference（pure_*_v1 の4件）・断層の判定（evaluate_fault_detection） | 実装（統合版の式を単独で書いた参照式と、統合版との一致を試験で確かめる） | #317 の命名規約（FEAR_LAB と同じ `pure_*_v1`）。Core に依存しない |
| pure_seismic_probe_v1                                          | 実装（感度つき probe の局所の損傷の参照式）。探索の adapter との突き合わせは未実装 | 下の「Pure / Reference と断層の判定」                 |
| GUI（震度の色・断層線の表示）                                           | 設計のみ（表示の仕様。描画は未実装。依存: #323 GUI）                 | 下の「GUI の表示仕様」                              |
| dataset recipe                                                 | 設計のみ（取得項目と校正の手順。学習は未実装。依存: 実戦の記録） | 下の「dataset recipe」                             |
| 学習（FragilityPredictor・PropagationPredictor・FaultLinePredictor） | 未実装（依存: dataset の蓄積）                                | Issue #390 の後続項目                              |
| 物理エンジン（#384）・optional physics experiment                      | 対象外（任意。v0 の source of truth にしない）                 | Issue #390 の方針                               |

## 構成

- `tools/seismic_radar/include/kadoka/seismic/seismic_radar.hpp` と `src/seismic_radar.cpp`: 型と計算。
- `tools/seismic_radar/include/kadoka/seismic/seismic_reference.hpp` と `src/seismic_reference.cpp`: Pure / Reference の参照式（`pure_*_v1`）と断層の判定。
- `tests/seismic_radar_test.cpp`: 検証（CTest 名 `kadoka_seismic_radar_test`）。
- `tests/seismic_reference_test.cpp`: 参照式と統合版の一致、probe の参照式、断層の判定（CTest 名 `kadoka_seismic_reference_test`）。
- `tools/seismic_radar/include/kadoka/seismic/seismic_board_rules.hpp` と `src/seismic_board_rules.cpp`: 盤面の入力（BoardCell）から構造グラフを作る規則と、玉の probe の感度（Core 非依存）。
- `tools/seismic_radar/include/kadoka/seismic/seismic_board_adapter.hpp` と `src/seismic_board_adapter.cpp`: Core の局面（Position）から BoardCell・構造グラフ・玉の probe の感度を作る adapter（Core に依存する唯一の部分）。
- `tests/seismic_board_rules_test.cpp`（CTest 名 `kadoka_seismic_board_rules_test`）、`tests/seismic_board_adapter_test.cpp`（CTest 名 `kadoka_seismic_board_adapter_test`）。
- `CMakeLists.txt`: ライブラリ `kadoka_shogi_seismic_radar`（純粋部分）と `kadoka_shogi_seismic_board_adapter`（Core に依存する adapter）と、上の試験の追記。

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

### 盤面の規則（節点と辺）

盤面の規則（`build_structural_graph`）は、Core の局面を読んだ `BoardCell`（81升の入力）から構造グラフを作ります。Core の関数は adapter だけが呼びます。

- 節点: 駒のある升ごとに1つ。種類は MaterialSupport、升は升の番号、識別子も升の番号にします（0以上80以下）。
- 安定度: 駒の側の利き（守り）と相手側の利き（攻め）の有無で決めます。両方あれば 0.5、攻めだけなら 0、それ以外は 1（#390 の仮の値）。
- 辺: 同じ側の駒が8近傍で隣り合うとき、両向きに1本ずつ作ります。伝わりやすさは 0.5（#390 の仮の値）。

退けた案: 利きの数で安定度を決める案と、駒の利きの経路から支えの辺の向きを作る案を退けました。Core の `is_square_attacked` は利きの有無を返すだけで、数と向きを得るには Core の改造が要るためです。

### 玉の probe

手番側の玉に対する2つの probe の感度を、[0,1] の値として求めます（`king_probe_features`）。

- KeySquareOccupation: 玉の8近傍のうち駒がある数 / 8。
- MobilityReduction: （玉が行けうる升の数 − 玉の合法手の数）/ 8。玉が行けうる升は、8近傍のうち手番側の駒が無い升です。合法手は `generate_legal_moves` のうち玉を動かす手の数です。

退けた案: 架空の着手（`after_move`）や駒を1つ足した局面の合法手数で減少を測る案を退けました。架空の局面の探索は重く、Position に駒を足す API も無いためです。両 probe は ProbeSet の先頭4件（probes_per_square ≤ 4）の外なので、`analyze_seismic` の伝播は変えません。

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
| kContestedStability | 0.5 | 利きが両側にある升の安定度（盤面の規則の仮の値。#390）          |
| kUndefendedStability | 0.0 | 相手の利きだけがある升の安定度（盤面の規則の仮の値。#390）      |
| kAdjacencyCoupling | 0.5 | 同じ側の隣接の伝わりやすさ（盤面の規則の仮の値。#390）          |
| 玉の感度の割る数    | 8 | 玉の周辺の升の数（KeySquareOccupation・MobilityReduction の正規化。#390） |

Issue 本文で値が決まっている項目（propagation_depth ≤ 3、important_squares ≤ 16、probes_per_square ≤ 4、root_top_n ≤ 8）は、その値を上限として扱います。

## telemetry と 1 手分のキャッシュ

- SeismicTelemetry（`summarize_telemetry`）: 節点ごとの probe の結果から、伝播の深さ・広がり・増幅率の最大と、震度の最大を求めます。節点が無ければ全て 0 です。断層線の数も含みます。出力先（探索の telemetry 規約 #384）は未実装です。
- TurnSeismicCache: 1 手の中で `analysis_for` を候補ごとに呼んでも、手の識別子と調整値（SeismicParams の既定の等値比較）が同じ間は解析を 1 回だけ作ります。手の識別子は呼び出し側が与えます。解析に失敗した時は、保持している内容を変えません。`compute_count` は実行回数で、キャッシュの効きを検査します。

## Pure / Reference と断層の判定

#317 の命名規約に従い、機械名は `pure_*_v1` にします。統合版の関数を呼ばず、式を単独で書きます。

| 機械名                              | 式                                               | 統合版との対応                  |
| -------------------------------- | ----------------------------------------------- | ------------------------ |
| pure_structural_sensitivity_v1   | 摂動の大きさ × (1 - 安定度)                              | 節点の局所の損傷（支えの無い節点の震度） |
| pure_attack_seismic_v1           | 揺さぶった節点の強さの最大                                   | AttackSeismicGain        |
| pure_reinforcement_seismic_v1    | min(補強量, 1 - 安定度) × 震度（節点ごと）                     | ReinforcementGain の1項      |
| pure_fault_line_v1 | 経路上の震度の平均（2節点以上） | FaultLine のスコア |
| pure_seismic_probe_v1 | 感度 × 摂動の大きさ × (1 - 安定度) | probe の局所の損傷（感度 1 で pure_structural_sensitivity_v1 と同じ） |

`evaluate_fault_detection` は、予測した断層の升と実際に崩れた升を比べます（benchmark の fault precision・recall・false fault rate）。

- precision = 一致数 / 予測数、recall = 一致数 / 崩れの数、false_rate = 1 - precision。予測が無ければ precision と false_rate は 0、崩れが無ければ recall は 0 です。
- 見逃し（missed_count）は崩れの数から一致数を引いた値です。
- 升は 0 以上 80 以下で、同じ列の中の重複は invalid_argument です。

pure_seismic_probe_v1 は、感度つき probe（KeySquareOccupation・MobilityReduction）の局所の損傷の参照式として追加しました。探索の adapter との突き合わせは未実装です。physics の参照（pure_physics_seismic_v1）は #384 の任意実験のため対象外です。

## GUI の表示仕様（設計のみ）

描画は #323 の GUI に従い、この節は表示の仕様だけを定めます。core の値は連続値のまま保持し、段階への変換は表示側で行います。

- 盤面の heatmap: SeismicIntensity を色へ写す。低い地点は安定、高い地点は脆弱。実際の色は theme に従う。段階（0〜7 風）は表示のための写像であり、core の値は変えない。
- 表示する項目: Epicenter（震源）・Fault Lines（断層線の節点を順に示す）・Seismic Intensity・Amplification・Propagation Depth・Stability Reserve・Aftershock の連鎖（v0 では未実装の項目は表示しない）。
- 候補手の内訳: 震源刺激（AttackSeismicGain）・自陣補強（ReinforcementGain）・最大震度・増幅率を並べる。値が無い項目は「-」と表示し、0 と区別する。
- 説明文: 震源の升、局所の変化の大きさ、伝播の大きさを、断層線の節点の順に文にする。

## dataset recipe（設計のみ）

学習の dataset は、実戦の局面を後から再解析して作ります。1 件の record は次の項目を持ちます。

- 局面（position）、probe の種類と位置、予測した崩れ（SeismicMap の升と断層線）
- 実際に後で崩れた構造（実戦の後の局面から、同じ節点の定義で作る）
- 伝播の経路、増幅率、false fault（予測したが崩れなかった）と missed fault（崩れたが予測しなかった）

FaultLinePredictor などの学習は、この record を集めてから行います。評価は evaluate_fault_detection の値（precision・recall・false_rate）と見逃しの数で行い、学習の結果を正解として扱わないよう、実戦の崩れと予測を分けて保存します。学習そのものは v1 の対象外です。

## 有界性と失敗

- 伝播の深さは 1 以上 3 以下。断層線の列挙は 4096 件で止めます。節点は 256 件まで。無限の伝播はしません。
- 不正な入力（識別子の重複、辺の端点の欠落、自己ループ、範囲外の安定度・升・結合・補強量・基礎評価、節点数の超過、候補数が root_top_n を超える）は `std::invalid_argument` を投げます。未知の節点の参照は `std::out_of_range` を投げます。
- 候補の効果は盤面の局面を変えません。盤面の情報は節点の値としてだけ読みます。

## 仕様不足（Issue #390）

Issue 本文に具体的な定義がなく、推測で決めていない項目です。決めた値は「数値の根拠」の表で仮の値として扱い、ここでは未定の内容を書きます（#390）。

| 項目 | 現状 | 未定の内容（#390） |
| --- | --- | --- |
| Aftershock（二次崩壊） | 未実装 | 一次崩壊の後に二次崩壊と判定する条件（閾値・対象の節点）が本文にない。深さ上限は2〜3と書かれている |
| v0 の構造特徴の抽出 | 盤面の規則は安定度（利き）と隣接の辺だけ | 釘付け・支えの依存、開いた筋、玉の周辺の守り、逃げ道、駒の支えの関係を、盤面からどう節点と辺にするかの規則がない |
| 増幅率の式 | 暫定で `(local + propagated) / local` | 本文の「増幅率 3.4x」の計算式が無い |
| Base strength floor | 仮の値 -0.5（数値の根拠の表） | 下限を下回った候補の扱い（除外か減点か）と、値の根拠が本文に無い |
| FaultLine・Epicenter の閾値 | 仮の値（数値の根拠の表と有界性の上限） | 断層線を高震度とみなす閾値と、震源の定義式が本文にない |
| 候補手の効果（AttackSeismicGain・ReinforcementGain の入力） | 呼び出し側が節点の集合で与える。Core の着手から作る adapter は未実装 | 依存先: 探索の1手の文脈（#382・TurnContext） |
| 学習と校正（FragilityPredictor など） | 未実装 | 実戦で崩れた局面のラベルの取得方法と、校正の手順の詳細 |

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
- 参照式の手計算の値、範囲外と経路の不足の拒否（`kadoka_seismic_reference_test`）。
- 統合版の単独の震度・断層線のスコア・補強の利得・攻めの利得が、参照式と一致すること（同じ試験）。
- 断層の判定の手計算（一致率 2/3、recall 1/2、false_rate 1/3）、空の予測と空の崩れ、重複と範囲外の拒否。
- probe の参照式の手計算（感度 1.0・摂動 0.5・安定度 0.2 で 0.4）と範囲外の拒否（`kadoka_seismic_reference_test`）。
- 盤面の規則（`kadoka_seismic_board_rules_test`）: 安定度の3段階、同じ側の隣接の両向きの辺だけ、升の数と駒の側の拒否、解析が通ること、玉の感度の手計算と範囲外の拒否。
- 盤面 adapter（`kadoka_seismic_board_adapter_test`）: 平手の局面の駒数（40、各20）、節点が40、解析が通ること、玉の感度（周辺の占有 2/8、合法手の減少 0）、玉が無い局面の拒否。
