# 運命の案内人 v0（純粋部分）

- 目的: 相手の望ましい未来を因果グラフで表し、前提条件の危険度と共通依存を数値で求め、候補手による前提破壊の得点から安全な候補を選ぶ純粋な計算の仕様を定めます。
- 状態: v0 の純粋部分を実装（Issue #387）。Core に依存する部分（未来の検出、前提の抽出、探索結果からの入口）は口と仕様だけを残し、後続で接続します。
- 最終確認日: 2026-12-23

## 要約

運命の案内人は、相手の良い手そのものを止めるのではなく、相手の未来が成立するための前提条件を逆算し、最も安く壊せて多くの危険な未来を同時に潰す前提を先に壊す公式AIです。v0 の純粋部分は、局面に依存しない次の計算だけを持ちます。

- 因果グラフ（`FateGraph`）の検査（添字、値の範囲、辺の役割、循環、探索量の上限）。
- 共通依存（`SharedDependency`）の件数: 前提から辺を辿って到達できる未来の目標の数。
- 危険度（`Criticality`）: `Necessity * FutureDamage * SharedDependency * Confidence / (DestroyCost + epsilon)`。
- 前提破壊の得点（`FateBreakScore`）: 候補手の前後の危険度の差を、全ての前提について合計した値。
- 選択: 基本評価の床（`strength_floor_cp`）を満たす候補のうち、前提破壊の得点が最大の手。床を外せば PURE_FATE_BREAK 相当になります。

実装は `tools/fate_guide/`、テストは `tests/fate_guide_test.cpp`、CMake の登録は `CMakeLists.txt` の `kadoka_shogi_fate_guide` と `kadoka_fate_guide_test` です。

## 対象と境界

| 境界                      | 役割                    | v0 の実装                    |
| ----------------------- | --------------------- | ------------------------- |
| `FutureEventDetector`   | 相手の有望な未来（PV・上位線）を検出する | 未接続（Core 接続として #387 の後続）  |
| `PrerequisiteExtractor` | 未来の直前局面から前提条件を抽出する    | 未接続（Core 接続として #387 の後続）  |
| `FateGraph` と検査         | 節と辺を持ち、仕様を検査する        | 実装済み（`validate_graph` など） |
| 共通依存・危険度・得点             | 数値の集計                 | 実装済み                      |
| 候補手後の因果グラフ              | 候補手を指した後の前提の状態を作る     | 未接続（Core 接続として #387 の後続）  |
| 強さの床と選択                 | 安全候補から前提破壊の最大を選ぶ      | 実装済み（`select_fate_break`） |

## 構成（データ）

- `NodeRole`: 未来の目標（`FutureEvent`）か前提条件（`Prerequisite`）か。
- `FateNodeType`: v0 の 7 種（升の支配、駒の存在・不在、開通、資源、成り、玉の逃げ道の消失）。
- `FateNode`: 役割、種類、必要度、危険度、確からしさ、壊す費用、証明済みかどうか。
- `FateEdge`: 前提（添字）から結果（添字）への依存。依存の強さと証明済みかどうか。仮説の辺は因果を確定しません。
- `FateGraph`: 節と辺。循環を持たないことを検査します。
- `FateBudget`: 既定値は根の候補 8、未来の目標 4、節 32（Issue #387 の v0 案）。`check_budget` で上限を確かめます。

## 計算

- 共通依存: 各前提から辺を辿り、到達した未来の目標を重複なく数えます。前提の前提も数えます。
- 危険度: 前提でない節は 0。前提は上の式で求めます。epsilon は `kCriticalityEpsilon`（1e-9、#387 の暫定値）です。
- 前提破壊の得点: 前提の節ごとの `before - after` の合計です。負になる時は危険が増えています。

## 選択

- 候補が無ければ位置は空です。
- 床が有る時は、最良の基本評価から床の幅以内の候補だけを比較します。既定の床は `kDefaultStrengthFloorCp`（50 cp、#387 の暫定値）です。
- 安全候補の中で前提破壊の得点が最大の候補を選びます。同点は添字の小さい候補を選びます。
- 床が負の時と、得点が有限でない時は拒否します。

## 完了条件の対応状況（Issue #387）

| 完了条件                             | 状態                                           |
| -------------------------------- | -------------------------------------------- |
| FutureEvent contract             | 未完（節の役割のみ。検出の契約は Core 接続で作る）                 |
| fixed v0 event detectors         | 未完（Core 接続）                                  |
| FateNode / FateEdge              | 完了（square と piece は Core 接続で加える）             |
| prerequisite extractor           | 未完（Core 接続）                                  |
| shared dependency aggregation    | 完了（`shared_dependency_counts`）               |
| Criticality                      | 完了（`criticality` と `criticality_scores`）     |
| DestroyCost                      | 入力として完了（算出は Core 接続で作る）                      |
| FateBreakObjective               | 完了（`fate_break_score` と `select_fate_break`） |
| top-N / K budget                 | 部分（上限の検査のみ。top-N の選抜は Core 接続）               |
| TurnContext shared graph         | 未完（1手1回の共有は Core 接続で作る）                      |
| deterministic fixtures           | 完了（`fate_guide_test` の固定データ）                 |
| telemetry                        | 未完                                           |
| Pure / Reference                 | 未完（参照実装との比較は後続）                              |
| GUI design                       | 未完                                           |
| offline causal reanalysis recipe | 未完                                           |

## 未解決事項

- 未来の検出と前提の抽出は、局面と合法手に依存するため未接続です（#387）。
- 候補手後の因果グラフを作る処理は、Core の着手と合法手が必要なため未接続です（#387）。
- 代替経路の再探索、ベンチマーク、GUI の表示は後続です（#387）。
- 危険度の未来の危険さは、v0 では節ごとの値をそのまま使います。複数の未来の危険さを合成する方法は未決定です（#387）。

## 検証

- `kadoka_fate_guide_test`: 危険度の式と範囲外の拒否、共通依存の件数（前提の前提を含む）、循環・添字・役割・値域・上限の拒否、前提破壊の得点の符号、強さの床・床の無効化・同点・空候補・負の床を検証します。
