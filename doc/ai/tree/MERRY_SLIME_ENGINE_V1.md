# 賢者メリースライム Engine 骨格 v1

- 目的: 評価・事前確率などの部品を交換可能に統合する最小Engine骨格と、randomizer=0の決定論経路の仕様を定めます。
- 状態: v1 骨格（Issue #16）。完了条件の骨格・統合・決定論・試験・設計書は達成し、依存先の実体は未実装です（後述）。
- 最終確認日: 2026-12-25

## 要約

`MerrySlimeEngine` は `Engine::search(Position, SearchLimits)` を実装し、根の合法手ごとに複数の `RootScorer`（と任意の `PriorProvider`）の出力を既存の `WeightedFusion` で統合します。最終選択は既存の `ArgmaxSelector`（randomizer=0）または `NearBestRandomizer`（randomizer>0）が担い、探索本体はランダム化しません。合法性は Core（`generate_legal_moves`）を正本とします。

## 境界

| 境界 | 役割 | v1 の実体 |
| --- | --- | --- |
| `RootScorer` | 候補手を評価し scale/weight/confidence 付きの統合入力にする | `AlphaBetaScorer`（既存 `Evaluator` + `AlphaBetaSearch`）。ML/NNUE value は未実装（#16 後続段階） |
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

## テスト

`tests/merry_slime_engine_test.cpp`: 部品差し替え、統合、randomizer=0 の再現性、固定 seed の再現性と同等集合内選択、明確差での不発、cancel・時間上限・Strict、不正設定。

## 仮の値

| 値 | 既定値 | 理由 | 確定に必要な測定 | 管理 |
| --- | --- | --- | --- | --- |
| `depth` | 2 | 根拠の測定が無い初期深さです（仮の値（#16））。 | 固定ベンチの深さ別 Elo・時間 | #16 |
| `node_limit_per_candidate` | 20000 | 候補ごとのノード上限の初期値です（仮の値（#16））。 | NPS と時間予算の実測 | #16 |
| `near_best_threshold` | 0.3 | 同等とみなす統合差の初期値です（仮の値（#16））。 | リーグ対局での同等判定と勝率 | #16 |
| `seed` | 1 | 既定 seed です（仮の値（#16））。対局/Participant 設定から注入して上書きします。 | なし（設定値） | #16 |
| `calibration_version` | "v1" | 統合方式の版の暫定名です（仮の値（#16））。 | calibration 実体の確定 | #204 |

## 未実装（依存）

完了条件のうち、engine skeleton・component aggregation・deterministic mode・tests・doc/ai は v1 で満たしています。次の項目は依存先が main に無いため未実装です。口（インターフェース）だけを用意しています。

| 項目 | 状態 | 依存 | 接続する口 |
| --- | --- | --- | --- |
| ML/NNUE value（ValueEvaluator） | 未実装（依存: #204） | 評価関数の実体とモデル形式（NNUE 系の方式選定は #244） | `RootScorer` |
| 定跡・policy の PriorProvider 実体 | 未実装（依存: #202, #233） | 定跡の領域仕様と policy の供給元。`prior` の値の意味（評価への加点か候補制御か）は未決定のため、実装せず #16 で決めます | `PriorProvider` |
| Expert・Novelty・Scout の実体 | 未実装（依存: #518, #250, #352） | 専門AI側の接続仕様 | `RootScorer` / `PriorProvider` |
| TT・position hash | 未実装（依存: #217） | 履歴付き局面の共通基盤。Core 側の position key は main に無い | 探索 v2 の SearchContext（未定） |
| 静止探索・PVS・aspiration | 未実装（依存: #204, #206） | AlphaBeta v2 の停止・探索基盤 | `AlphaBetaScorer` の内部 |
| confidence adapter（decision_confidence） | 未実装（依存: #206, #261） | root 候補の安定性の観測と校正 | `MerrySlimeTelemetry` の拡張（未定） |
| Dataset Registry 連携 | 未実装（依存: #547） | 学習データの provenance と role 分離 | `MerrySlimeTelemetry` と `config_hash` |
| ベンチ昇格ゲート | 未実装（依存: #50） | Champion/Candidate 評価ゲート | `config_hash` による比較 |

依存先の番号は Issue のタイトルから対応づけた候補です。依存先の Issue を実装する時に、この表を更新します。
