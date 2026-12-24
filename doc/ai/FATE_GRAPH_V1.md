# 運命の案内人 Fate Graph v1

- 目的: Issue #387 の「相手の望ましい未来の前提条件を逆算し、因果鎖の弱点を先に破壊する」公式AIのうち、探索・Core・対局評価に依存しない純粋部分の仕様と達成状況を定めます。
- 状態: v1 実装（純粋層のみ。未来事象の検出・前提の抽出・Core 接続は未実装。達成状況は後述）
- 最終確認日: 2026-12-23
- 関連: [Issue #387](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/387)、[Issue #382](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/382)（Primary の構成）、[Issue #378](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/378)（SpecialtyObjective への接続）、[シーソー v1](SEESAW_V1.md)（純粋層と接続層の分け方の先例）

## 要約

運命の案内人は、相手の望ましい未来（FutureGoal）から、その成立に必要な前提条件（FateNode）を依存の辺（FateEdge）でたどり、前提の共有依存と臨界度（Criticality）を求めます。候補手が前提をどれだけ壊すかを前提破壊の得点（FateBreakScore）で測り、基礎評価の強さの下限を守ったうえで、得点が最大の手を選びます。

この文書の実装は `tools/fate_graph`（標準ライブラリのみ）の純粋関数です。未来事象の検出、前提の抽出、反事実による必要性の確かめ、Core 盤面からの値の算出は含みません。それらは呼び出し側が Core と探索から作って渡す後続単位です。

## 範囲と対象外

- 対象: 前提グラフの型と検査、未来ごとの共有依存の集計、臨界度の式、候補手の前提破壊の得点、強さの下限と予算つきの着手選択、決定的な同点の扱い。
- 対象外（未実装。理由を併記）:
  - 未来事象の検出（依存: Core の盤面と合法手、探索の PV）
  - 前提の抽出（依存: 探索の PV と Core の盤面）
  - 反事実による必要性の確認（依存: Core の局面更新と探索の再実行）
  - DestroyCost の算出（依存: Core の利きと駒の取り方）
  - 相手の上位 K 本の PV の抽出（依存: 探索）
  - SpecialtyObjective・TurnContext への接続（依存: 対局評価と #378 の TurnContext）
  - AND/OR の前提と代替経路の再探索（依存: 探索）
  - 探索の設定ハッシュを含むキャッシュ（依存: 探索の設定）
  - GUI（依存: #323）、テレメトリ（依存: 探索と Core）、Pure/Reference と対局評価（依存: 対局評価）、オフライン因果再分析（依存: 棋譜の再分析）

## 構成

| ファイル                                                  | 役割                            | 依存                        |
| ----------------------------------------------------- | ----------------------------- | ------------------------- |
| `tools/fate_graph/include/kadoka/fate/fate_graph.hpp` | 型・公開関数の宣言                     | 標準ライブラリ                   |
| `tools/fate_graph/src/fate_graph.cpp`                 | 検査・共有依存・臨界度・得点・選択の実装          | 標準ライブラリ                   |
| `tests/fate_graph_test.cpp`                           | 固定グラフによる検査（`fate_graph_test`） | `kadoka_shogi_fate_graph` |

CMake の登録は `kadoka_shogi_fate_graph`（ライブラリ）と `fate_graph_test`（テスト）です。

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

## 予算と未確定の値

仕様が固まっていない数値は、Issue #387 の提案値と鳴（[鳴 v1](MEI_PROMOTION_V1.md)）の許容差の桁に合わせました。

| 値                | 既定値  | 理由                                                  | 確定に必要な測定        | Issue |
| ---------------- | ---- | --------------------------------------------------- | --------------- | ----- |
| `top_n`          | 8    | Issue #387 の提案値（N ≤ 8）                              | 対局評価での得点と時間の比較  | #387  |
| `max_fate_nodes` | 32   | Issue #387 の提案値（max_fate_nodes ≤ 32）                | 探索時間と前提抽出の件数の計測 | #387  |
| `epsilon_cp`     | 0.05 | 鳴の標準プリセットの `epsilon_promotion`（0.05）と同じ桁。評価値の単位を揃える | 同一条件の対局での強さの比較  | #387  |
| 臨界度の分母の下限        | 1e-9 | 既存の比率の許容誤差（`dataset_split` の `kRatioTolerance`）と同じ桁 | 不要（数値誤差の防止のみ）   | #387  |

`top_k`（相手の PV の本数）は、探索から PV を取る後続単位で定めます。この層では扱いません。

## 完了条件の達成状況

| 完了条件（Issue #387）                 | 状況                                                                                                   |
| -------------------------------- | ---------------------------------------------------------------------------------------------------- |
| FutureEvent contract             | 種類（`FutureEventType`）と未来（`FutureGoal`）まで実装。検出は未実装（依存: Core・探索）                                       |
| fixed v0 event detectors         | 未実装（依存: Core の盤面と合法手、探索の PV）                                                                         |
| FateNode/FateEdge                | 実装済み（型・範囲・参照・非巡回の検査を含む）                                                                              |
| prerequisite extractor           | 未実装（依存: 探索の PV と Core の盤面）                                                                           |
| shared dependency aggregation    | 実装済み（`evaluate_criticality`）                                                                         |
| Criticality                      | 実装済み（`criticality_value`）                                                                            |
| DestroyCost                      | 入力として受け取る。Core からの算出は未実装（依存: Core の利き）                                                               |
| FateBreakObjective               | 得点関数 `fate_break_score` と選択 `select_fate_break_move` まで実装。SpecialtyObjective への接続は未実装（依存: 対局評価・#378） |
| top-N/K budget                   | `FateBudget` と `validate_fate_budget` で `top_n`・`top_k`・`max_fate_nodes` の範囲（#387 の提案上限）を検査する。`top_k` で PV を取る処理は未実装（依存: 探索） |
| TurnContext shared graph         | 未実装（依存: #378 の TurnContext）                                                                          |
| deterministic fixtures           | 固定グラフの検査を実装。局面からの固定局面は未実装（依存: Core）                                                                  |
| telemetry                        | 数値の要約（`FateTrace`、`summarize_fate_trace`）まで実装。探索時間と Core の値の記録は未実装（依存: 探索と Core）                    |
| Pure/Reference                   | 未実装（依存: 対局評価）                                                                                        |
| GUI design                       | 未実装（依存: #323）                                                                                        |
| offline causal reanalysis recipe | 未実装（依存: 棋譜の再分析）                                                                                      |

## 検証

- `fate_graph_test`（ctest の `fate_graph_test`）: 共有依存（同じ未来の1回計数、未来ノードの除外、未証明の辺の数）、臨界度の式と分母の下限、前提破壊の得点（負の得点を含む）、強さの下限の内外、同点、予算（top_n）、空候補、不正入力の拒否、予算の上限（`FateBudget`）、テレメトリの要約（強さ0の辺を未証明に数えないことを含む）を検査する。
- 未実施: 対局での強さの比較、探索時間の計測、既存の対局評価への接続。

## 未解決の事項

- 前提の因果性（必要性）は、この層では推定の入力として扱う。反事実による確認は後続単位で実装する。
- AND/OR の前提と代替経路は v3 の要件だが、探索を必要とするため後続単位にする。
