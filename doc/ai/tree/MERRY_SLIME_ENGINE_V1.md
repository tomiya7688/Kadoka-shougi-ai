# 賢者メリースライム Engine 骨格 v1

- 目的: 評価・事前確率などの部品を交換可能に統合する最小Engine骨格と、randomizer=0の決定論経路の仕様を定めます。
- 状態: v1 骨格（Issue #16）。完了条件の一部が達成、残りは後続段階です（後述）。
- 最終確認日: 2026-12-23

## 要約

`MerrySlimeEngine` は `Engine::search(Position, SearchLimits)` を実装し、根の合法手ごとに複数の `RootScorer`（と任意の `PriorProvider`）の出力を既存の `WeightedFusion` で統合します。最終選択は既存の `ArgmaxSelector`（randomizer=0）または `NearBestRandomizer`（randomizer>0）が担い、探索本体はランダム化しません。合法性は Core（`generate_legal_moves`）を正本とします。

## 境界

| 境界 | 役割 | v1 の実体 |
| --- | --- | --- |
| `RootScorer` | 候補手を評価し scale/weight/confidence 付きの統合入力にする | `AlphaBetaScorer`（既存 `Evaluator` + `AlphaBetaSearch`）。ML/NNUE value は `NnueValuePrior`（PriorProvider）として実装済み（下記） |
| `PriorProvider` | 定跡・ML policy 由来の候補 prior を返す | I/F のみ。実体は未実装（#16 後続段階） |
| `ScoreFusion` | scale 正規化と weight×confidence による統合 | 既存 `WeightedFusion` |
| `MoveSelector` | 最終選択 | 既存 `ArgmaxSelector` / `NearBestRandomizer` |

Expert・Novelty・Scout 等の専門AIは main に実体がありません。`RootScorer` / `PriorProvider` を実装する差し替え部品として接続する予定で、実体は #16 の後続段階で扱います。

## 統合と正規化

各入力の値は `scale` で割って共通の単位（歩1枚が約1.0）へ正規化し、`weight × confidence` で加重平均します。値が空の入力は統合から外れ、全入力が空の候補は候補から除きます。`calibration_version` と部品名は設定 hash に含め、統合方式を追跡できます。

## SearchLimits の受け方

- `depth_limit`: 設定の深さとの小さい方を使います。
- `node_limit`: 候補ごとのノード上限との小さい方を使います。
- `time_limit`: 候補ごとに確かめ、超過なら評価済みの候補だけで選びます。1つも無ければ合法手の決定的先頭です。Strict では無視します。
- 外部 cancel: `request_cancel()` が常に有効です（`inf` でも受け付けます）。

## randomizer と決定論モード

- `randomizer = 0`: 最高点（同点は先頭）を選ぶ完全決定論です。seed に依存しません。
- `randomizer > 0`: 最高点から `near_best_threshold` 以内の同等集合の中だけで確率選択します。明確な差では不発です。
- seed は設定から注入し、呼び出しごとに seed から乱数源を作り直すため、同じ入力・同じ seed なら同じ手になります。
- `DeterminismLevel::Logical`: 同一 build・同一設定で同一結果。`Strict`: 時間上限を無視する検証用です。v1 は単一スレッドです。
- `telemetry()` が停止理由・設定 hash・randomizer 発動の有無を返します。

## 部品の失敗の隔離

`RootScorer::score` と `PriorProvider::prior` が例外を投げても `search` は止めません。失敗した部品の入力だけを欠損として統合から外し、失敗の部品名を `telemetry().component_failures` に1回の失敗ごとに1件記録します。結果の `info` には `component_failures=<件数>` を付けます。全部品が失敗した場合は、候補が0件なので合法手の決定的先頭を返します（テスト: `test_component_failure`）。

## テスト

`tests/merry_slime_engine_test.cpp`: 部品差し替え、統合、randomizer=0 の再現性、固定 seed の再現性と同等集合内選択、明確差での不発、cancel・時間上限・Strict、不正設定。

## NNUE風 value（PriorProvider 実体）

`tools/merry_slime/.../nnue_value_prior.hpp`: 小さい単層NNUE風value（CPU・float）。特徴量は手番側視点の盤（相対色2×駒種14×81マス）と持ち駒（2×7）で、clipped ReLU の後に出力重みで内積します。`NnueWeights::load`（テキスト形式 `KMNNUE1 <hidden>`）で重みを読み込みます。学習は行いません。`NnueValuePrior` は着手後の局面の評価を符号反転して根視点の `FusionInput` にします。加算順が固定のため、同一build・同一入力で同じ値です。テストは `tests/merry_slime_nnue_prior_test.cpp`（往復・不正入力・再現性）です。Expert・Novelty・Scout の実体は main に無く、Issue #16 の後続段階です。

## 完了条件の状況（Issue #16）

| 完了条件 | 状況 | 依存先・未達の理由 |
| --- | --- | --- |
| engine skeleton | 達成 | - |
| component aggregation | 達成（RootScorer / PriorProvider / WeightedFusion） | 実体の HandcraftedEvaluator・ML value は後続 |
| deterministic mode | 達成（Logical / Strict、randomizer=0 は完全決定論） | TT・並列探索の決定論は後続 |
| tests | 達成（部品差替え・統合・決定論・cancel・Strict・失敗隔離） | - |
| doc/ai | 達成（本書） | - |
| 部品失敗の隔離 | 達成（本書「部品の失敗の隔離」） | - |
| SearchLimits と InferenceStopPolicy の adapter | 未実施 | 依存: `ai_package::InferenceStopPolicy` の confidence stop（後続） |
| decision_confidence（version付き） | 未実施 | 依存: root MultiPV と PV 安定性を持つ探索本体（後続） |
| 評価成分の scale / calibration 定義 | 一部（scale は部品ごとに指定。calibration の版は設定 hash に含む） | 依存: 校正データ（Dataset Registry、後続） |
| ablation 用 feature flag | 未実施 | 依存: 探索 heuristic 本体（TT・静止探索。後続） |
| Expert 証拠契約（Evidence） | 未実施 | 依存: #443 統合親の契約、専門 AI の実体（main に無い） |
| Dataset Registry への provenance 記録 | 未実施 | 依存: Dataset Registry 連携（後続） |
| train / validation / benchmark / league_eval の混入防止 | 未実施 | 依存: Dataset Registry の role 分離（後続） |
| policy / value / calibration / opening / search params の独立 version | 未実施 | 依存: 学習・定跡の実体（後続） |
| 固定局面 benchmark と A/B 昇格ゲート | 未実施 | 依存: AI League と対局基盤への接続（後続） |
| 手法ごとの provenance・license | 未実施 | 依存: 採用手法の決定（後続） |

## 未達（後続）

NNUE重みの学習と配布（Issue #16）・TT・静止探索・confidence/con adapter・MLモデル接続・定跡実体・Dataset Registry 連携・ベンチ昇格ゲートは #16 の後続段階です。
