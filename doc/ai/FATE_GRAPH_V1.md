# 運命の案内人 Fate Graph v1

- 目的: Issue #387 の「相手の望ましい未来の前提条件を逆算し、因果鎖の弱点を先に破壊する」公式AIのうち、探索・Core・対局評価に依存しない純粋部分の仕様と達成状況を定めます。
- 状態: v1 実装（純粋層と Core 接続層。TurnContext・Registry・対局評価への接続は未接続）
- 最終確認日: 2026-12-31
- 関連: [Issue #387](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/387)、[Issue #382](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/382)（Primary の構成）、[Issue #378](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/378)（SpecialtyObjective への接続）、[シーソー v1](SEESAW_V1.md)（純粋層と接続層の分け方の先例）

## 要約

運命の案内人は、相手の望ましい未来（FutureGoal）から、その成立に必要な前提条件（FateNode）を依存の辺（FateEdge）でたどり、前提の共有依存と臨界度（Criticality）を求めます。候補手が前提をどれだけ壊すかを前提破壊の得点（FateBreakScore）で測り、基礎評価の強さの下限を守ったうえで、得点が最大の手を選びます。

実装は `tools/fate_graph` の2層です。純粋層（`fate_graph`、標準ライブラリのみ）がグラフと計算式を持ち、Core 接続層（`core_adapter`・`fate_decision`）が局面から未来事象と前提を作り、着手を決めます。

## 範囲と対象外

- 対象: 前提グラフの型と検査、未来ごとの共有依存の集計、臨界度の式、候補手の前提破壊の得点、強さの下限と予算つきの着手選択、決定的な同点の扱い。
- 対象（Core 接続層）: v0 の8種の事象検出、前提の抽出、介入による必要度と DestroyCost、top-N/K の予算、手番内の解析共有、SpecialtyObjective、テレメトリ、Pure/Reference 6種、再分析のラベル生成。
- 未接続（他 Issue の実装に繋ぐ口）:
  - `TurnContext` へ `FateTurnContext` を持たせる接続（依存: #378）
  - 探索の PV を `ThreatLine` として渡す接続（依存: #382 の SearchEvidence）
  - GUI の描画（依存: #323）。設計は下の節です。
  - Participant Registry への登録と固定条件の対局・強さの評価（依存: #205、#317）

## 構成

| ファイル                                              | 役割                                      | 依存                      |
| ----------------------------------------------------- | ----------------------------------------- | ------------------------- |
| `tools/fate_graph/include/kadoka/fate/fate_graph.hpp` | 型・公開関数の宣言                        | 標準ライブラリ            |
| `tools/fate_graph/src/fate_graph.cpp`                 | 検査・共有依存・臨界度・得点・選択の実装  | 標準ライブラリ            |
| `tests/fate_graph_test.cpp`                           | 固定グラフによる検査（`fate_graph_test`） | `kadoka_shogi_fate_graph` |
| `tools/fate_graph/{include,src}/…/core_adapter.*`     | 事象検出・筋の収集・前提抽出・介入        | Core、alpha_beta          |
| `tools/fate_graph/{include,src}/…/fate_decision.*`    | 着手決定・共有・Objective・変種・再分析   | 上記、specialty           |
| `tests/fate_core_test.cpp`                            | 固定局面の検査（`fate_core_test`）        | `kadoka_shogi_fate_core`  |

CMake の登録は `kadoka_shogi_fate_graph`・`kadoka_shogi_fate_core`（ライブラリ）と `fate_graph_test`・`fate_core_test`（テスト）です。

## データ構造

- `FutureEventType`: 未来事象の種類。v0 の8種（詰み、玉周辺への侵入、大きな駒得、成り、筋の開通、突破、要所の占有、玉の逃げ道の除去）。
- `FateNodeType`: 前提の種類。v0 の7種（マス支配、駒の存在、駒の不在、開いた筋、物的資源、成りの到達、玉の逃げ道の除去）。
- `FateEdgeStatus`: 辺が `Unproven`（相関からの推定にとどまる）か `Proven`（必要性が確かめられた）か。未証明の辺を証明済みとして扱わない。
- `FateNode`: 必要度 `necessity`、危険の大きさ `damage`、確からしさ `confidence`、壊す費用 `destroy_cost`。
- `FateEdge`: 前提から結果への辺。`dependency_strength` が 0 の辺は依存として数えない。
- `FutureGoal`: 未来の識別子・種類・根ノード。
- `FateGraph`: ノード・辺・未来の一覧。有向非巡回であること。

## 計算式

共有依存 `SharedDependency(P)` は、前提 P が到達できる未来の数です。未来ごとに根から前提の辺を逆向きにたどり、到達したノードを1回ずつ数えます。同じ未来へ複数の経路で届いても1回です。未来ノード自身は前提として数えません。

臨界度は次の式です（Issue #387 の式を、分母の下限つきで実装）。

```text
Criticality(P) = necessity × damage × SharedDependency × confidence / (destroy_cost + 1e-9)
```

候補手 a の前提破壊の得点は、a が変える前提の臨界度の減少の和です。

```text
FateBreakScore(a) = Σ_P ( Criticality_before(P) − Criticality_after_a(P) )
```

候補手の後も、共有依存と危険の大きさは変わらないものとして扱います。候補手が一覧に入れた前提だけを変えたものとみなし、一覧にない前提は変わらないとします。

## 着手選択の規則

1. グラフと設定を検査する。
2. 候補を基礎評価の高い順に並べ（同点は `move_index` の小さい順）、上位 `top_n` 手に絞る。
3. 強さの下限（`apply_strength_floor` が真のとき）は、最良の基礎評価から `epsilon_cp` 以内の手だけを選択の対象にする。
4. 対象の手の前提破壊の得点を求め、最大の手を選ぶ。同点は並び順の先頭（基礎評価が高く、`move_index` が小さい手）を残す。
5. 候補が空なら `NoCandidates` を返し、手を選ばない。

## Core 接続層の仕様と選んだ理由

### 相手の筋

こちらが手を抜いた（手番を渡した）と仮定し、相手の1手と、続けて指す2手目を調べます。応手を含む探索の PV は `ThreatLine` として同じ入口へ渡せます。退けた案は、AlphaBeta の読み筋だけを使う案です。現在の探索は PV を返さず、こちらの最善応手を含む筋では「放置すると起きる未来」が消えるためです。自玉に王手がある局面は筋を作らず、基礎評価の最善手を選びます。着地した駒がただで取られる筋は、相手の悪手が前提の未来として捨てます。

### 事象の定義と危険の大きさ

危険の大きさは歩を1とする固定表で、実測まで仮の値です（#387）。

| 事象             | 判定                                                    | 危険の大きさ   |
| ---------------- | ------------------------------------------------------- | -------------- |
| 詰み             | 指した後が詰み（詰将棋の読みはしない）                  | 20             |
| 玉周辺への侵入   | 着地が自玉の隣接8マス                                   | 4              |
| 大きな駒得       | 銀以上の価値の駒を取る                                  | 取った駒の価値 |
| 成り             | 成る手                                                  | 3              |
| 筋の開通         | 動かしていない飛角（成駒を含む）の届くマスが2以上増える | 2              |
| 突破             | 盤上の駒が自陣3段へ外から入る                           | 2              |
| 要所の占有       | 5五か自玉の頭へ着地                                     | 1              |
| 玉の逃げ道の除去 | 自玉の逃げられる隣接マスが減る                          | 2              |

### 前提、必要度、辺

- 前提は、動かす駒の存在（打つ手は持ち駒）、通り道が開いていること、着地点が空くか取る対象があること、着地点の支えの利き、成りの到達、自玉の位置です。
- 必要度は、同じ事象（種類とマス）へ最短手数で届く筋のうち、その前提を使う割合です。代替の筋が多いほど下がります（OR の前提）。1本の筋の中の前提はすべて必要（AND）とします。退けた案は1本の PV だけで必要度を1とする案で、偶然出た駒を原因と誤認します。
- 先行手で作る条件には、現在成立する先行手の前提から辺を引きます。辺はすべて `Unproven`（仮説）で、証明済みにしません。
- 確からしさは 1/手数です（#387 仮の値）。

### 介入、DestroyCost、基礎評価

- こちらの合法手を指した局面で、前提の成立と、筋が同じ事象へ届くか（代替経路の再確認）を調べます。前提が崩れ、依存する事象の一部が消えた場合に、必要度を生き残った事象の割合へ下げます。依存する事象がすべて消えた場合も下げます。
- 王手の手は一時しのぎなので、筋が消えたと数えません。
- DestroyCost は、その前提を壊せる手のうち最小の `0.1 + 露出する駒損` です。露出する駒損は、着地点に相手の利きがある時の「差し出す駒 − 取った駒」です。壊せる手がなければ10です（#387 仮の値）。
- 基礎評価は `alpha_beta` の駒得評価（深さ1、歩=1 に換算）です。壊し具合を調べるのは基礎評価の上位 `top_n` 手だけです。
- 解析の予算は `top_k`=4、`max_fate_nodes`=32、事象ごとの筋の上限 `max_routes`=16（#387 仮の値）です。上限を超える筋は合法手の生成順で捨てます。

### 共有、停止理由、テレメトリ

`FateTurnContext` は SFEN・解析設定・検出器と抽出器の版が同じ間、解析を共有します。停止理由は `Selected`、`NoThreat`、`NoLegalMoves`、`Cancelled` です。取消した解析は保持しません。乱数は使わず、同じ入力には同じ結果を返します。テレメトリは `trace_json`（版、未来、前提の臨界度・費用・共有依存、候補の得点）です。

## Pure/Reference

`FateVariant` で切り替えます。Pure は強さの下限を外します。

| 識別名                              | 得点                         |
| ----------------------------------- | ---------------------------- |
| `pure_future_event_detector_v1`     | 消えた未来の危険の大きさの和 |
| `pure_prerequisite_extractor_v1`    | 壊した前提の必要度の和       |
| `pure_fate_graph_v1`                | 必要度 × 共有依存            |
| `pure_critical_prerequisite_v1`     | 臨界度が最大の前提だけ       |
| `pure_fate_break_objective_v1`      | 全式                         |
| `pure_shared_dependency_breaker_v1` | 共有依存が2以上の前提だけ    |

## GUI 設計（実装は #323）

入力は `trace_json` と SFEN だけです。盤面の横に次を表示します。

1. 危険な未来の一覧（種類、マス、危険の大きさ、筋の数）。選ぶと盤上の対象マスを強調します。
2. 前提の一覧を臨界度の降順で表示します（種類、マス、DestroyCost、共有依存の数）。依存の辺は「仮説」と分かる破線で描きます。
3. 候補手の一覧（基礎評価、FateBreakScore、下限の内外）。候補を選ぶと前後の FateGraph を並べます。

前後比較と辺の描画に必要な項目（辺の一覧、候補後の必要度）は現在の trace にないため、#323 の実装時に `FateAnalysis` から追加します。

## オフライン因果再分析の手順

1. 棋譜から、相手の事象（上の8種）が実際に起きた手を `detect_future_events` で探します。
2. その手の前の、こちらの手番の局面へ戻し、実際の相手の手を `ThreatLine` にします。
3. `reanalyze_position` に対局結果（呼び出し側の尺度）と一緒に渡します。全合法手を介入として試し、前提ごとの必要度と壊せる手の割合（destroyability）を得ます。
4. `FateCausalRecord` を、自己棋譜・外部・生成データの由来を分けて保存します。
5. ラベルは観察と1手の介入からの仮説です。深い反事実探索と `PrerequisitePredictor` の学習は、データが集まった後の作業です（#387）。

## 予算と未確定の値

仕様が固まっていない数値は、Issue #387 の提案値と鳴（[鳴 v1](MEI_PROMOTION_V1.md)）の許容差の桁に合わせました。

| 値                 | 既定値 | 理由                                                                           | 確定に必要な測定               | Issue |
| ------------------ | ------ | ------------------------------------------------------------------------------ | ------------------------------ | ----- |
| `top_n`            | 8      | Issue #387 の提案値（N ≤ 8）                                                   | 対局評価での得点と時間の比較   | #387  |
| `max_fate_nodes`   | 32     | Issue #387 の提案値（max_fate_nodes ≤ 32）                                     | 探索時間と前提抽出の件数の計測 | #387  |
| `epsilon_cp`       | 0.05   | 鳴の標準プリセットの `epsilon_promotion`（0.05）と同じ桁。評価値の単位を揃える | 同一条件の対局での強さの比較   | #387  |
| 臨界度の分母の下限 | 1e-9   | 既存の比率の許容誤差（`dataset_split` の `kRatioTolerance`）と同じ桁           | 不要（数値誤差の防止のみ）     | #387  |

`top_k`・`max_routes` は上の「介入、DestroyCost、基礎評価」に記します。

## 完了条件の達成状況

| 完了条件（Issue #387）           | 状況                                                            |
| -------------------------------- | --------------------------------------------------------------- |
| FutureEvent contract             | 実装済み（`FutureEvent`・`FutureGoal`）                         |
| fixed v0 event detectors         | 実装済み（`detect_future_events`、8種）                         |
| FateNode/FateEdge                | 実装済み                                                        |
| prerequisite extractor           | 実装済み（`analyze_fate`）                                      |
| shared dependency aggregation    | 実装済み                                                        |
| Criticality                      | 実装済み                                                        |
| DestroyCost                      | 実装済み（1手の露出による簡略版）                               |
| FateBreakObjective               | 実装済み（`FateBreakObjective`、`decide_fate_move`）            |
| top-N/K budget                   | 実装済み                                                        |
| TurnContext shared graph         | 共有は `FateTurnContext` で実装。#378 の TurnContext へは未接続 |
| deterministic fixtures           | 実装済み（`fate_core_test`）                                    |
| telemetry                        | 実装済み（`trace_json`）                                        |
| Pure/Reference                   | 6種を実装。Registry 登録と対局評価は未接続（#205、#317）        |
| GUI design                       | 設計済み（描画は #323）                                         |
| offline causal reanalysis recipe | 手順とラベル生成を実装                                          |

## 検証

- `fate_graph_test`（ctest の `fate_graph_test`）: 共有依存（同じ未来の1回計数、未来ノードの除外、未証明の辺の数）、臨界度の式と分母の下限、前提破壊の得点（負の得点を含む）、強さの下限の内外、同点、予算（top_n）、空候補、不正入力の拒否を検査する。
- `fate_core_test`: 事象検出、先後反転した脅威局面での決定性・予算・Pure 6種、脅威なし・取消、Objective の範囲、再分析ラベル。
- 参考計測（2026-12-31、1コア、-O2）: 平手初期局面は約0.1秒、持ち駒の多い中盤の1局面は約8秒。
- 未実施: 対局での強さの比較。

## 未解決の事項

- 持ち駒の多い局面は1手に数秒かかります。差分更新などの高速化と、時間制御への組み込みが必要です（#387）。
- 必要性は1手の介入による近似で、証明ではありません。
- 事象の閾値と危険の大きさは、実測で見直します（#387）。
