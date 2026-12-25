# 賢者メリースライム Engine 骨格 v1

- 目的: 評価・事前確率などの部品を交換可能に統合する最小Engine骨格と、randomizer=0の決定論経路の仕様を定めます。
- 状態: v1 骨格（Issue #16）。完了条件の一部が達成、残りは後続段階です（後述）。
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

`tests/merry_slime_engine_test.cpp`: 部品差し替え、統合、randomizer=0 の再現性、固定 seed の再現性と同等集合内選択、明確差での不発、cancel・時間上限・Strict、Strict で時間上限を付けても結果が再現すること、不正設定。

## 完了条件の状態（Issue #16）

| 完了条件 | 状態 | 根拠・残件 |
| --- | --- | --- |
| engine skeleton | 済 | `MerrySlimeEngine` が `Engine::search` を実装 |
| component aggregation | 済 | `RootScorer` / `PriorProvider` を `WeightedFusion` で統合。Prior の実体は未実装 |
| deterministic mode | 済 | Logical / Strict。randomizer=0 は seed に依存しない |
| tests | 部分 | 上記の試験。TT・confidence 等の未実装部分の試験は無い |
| doc/ai | 済 | 本書。後続段階は下記 |
| MerrySlimeEngine が既存 Engine/Runtime 境界だけで対局可能 | 部分 | `Engine` I/F での探索は確認済み。Runtime 経由の対局試験は未実施 |
| SearchLimits と InferenceStopPolicy の adapter | 未着手 | confidence の定義（下記）が無いため停止条件の入力を決められない（仕様不足: #16） |
| `inf` で外部 cancel 可能な契約 | 済 | `request_cancel()` は時間・深さ上限の指定に関係なく有効。試験あり |
| 評価成分の scale/calibration の定義 | 部分 | scale の正規化方式のみ。cp 換算の calibration 値は未定（仕様不足: #16） |
| root randomizer を探索本体から分離 | 済 | 最終選択層（`ArgmaxSelector` / `NearBestRandomizer`）だけで乱数を使う |
| strict deterministic benchmark mode | 部分 | Strict は時間上限を無視し、再現性を試験。固定局面ベンチ用の入力セットは未作成 |
| 探索 heuristic の feature flag によるablation | 未着手 | 探索本体（TT・ordering 等）が未実装のため |
| Dataset Registry への生成元・対戦相手・設定hash の記録 | 未着手 | `config_hash` は実装済み。Registry 連携は別 Issue の仕様待ち（仕様不足: #16） |
| train/validation/benchmark/league_eval の混入防止テスト | 未着手 | Dataset Registry 連携後に実施 |
| policy/value/calibration/opening/search params の独立 version 管理 | 未着手 | `calibration_version` のみ。他の版は未定義 |
| 固定局面 benchmark とリーグ A/B 昇格ゲート | 未着手 | 採否の数値基準が未定義（推測の数値は入れない。仕様不足: #16） |
| 採用する公開手法ごとの provenance・license・benchmark 証跡 | 未着手 | 採用手法が未決定 |

## 未達（後続）

TT・静止探索・confidence/con adapter・MLモデル接続・定跡実体・Dataset Registry 連携・ベンチ昇格ゲートは #16 の後続段階です。上の表の「仕様不足」は、数値基準や入力の定義が Issue 側で決まるまで実装しません。
