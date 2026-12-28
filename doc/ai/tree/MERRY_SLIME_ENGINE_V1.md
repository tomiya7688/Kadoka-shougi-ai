# 賢者メリースライム Engine 骨格 v1

- 目的: 評価・事前確率などの部品を交換可能に統合する最小Engine骨格と、randomizer=0の決定論経路の仕様を定めます。
- 状態: v1 骨格（Issue #16）。完了条件の一部が達成、残りは後続段階です（後述）。
- 最終確認日: 2026-12-28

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

### 評価成分の単位と scale（完了条件の定義）

| 成分 | 生の値の単位 | `scale` の既定 | 統合後の単位 | 備考 |
| --- | --- | --- | --- | --- |
| `AlphaBetaScorer`（`Evaluator` の出力） | cp（歩=100、駒価値は `piece_value` の表） | 100（歩1枚=1.0） | 歩 | 詰みは `kMateScore`（1000000）を入力し、統合で歩単位へ変換される |
| `PriorProvider`（定跡・ML policy） | 部品が定める値（既定は未実装） | 部品ごとに明示 | 歩 | prior の scale と calibration は部品の版（`opening_version`・`policy_version`）で管理する |
| 統合結果から根の出力へ | 歩 | - | cp（×100、整数に丸め、±2e9 で飽和） | `result.score_cp` と `telemetry` の値 |

- `scale` は正の有限値、`weight` は0以上の有限値に限り、範囲外は `std::invalid_argument` にします。
- cp 換算（calibration）の実測による校正は未実施です。`calibration_version` を上げる時は、この表と設定 hash を同じ作業で更新します。
- ML/NNUE の value は未接続のため、その scale と校正は後続段階で定めます。

### 完了条件の対応（Issue #16、2026-12-28 時点）

| 完了条件 | 判定 | 根拠・残り |
| --- | --- | --- |
| engine skeleton | 達成 | `MerrySlimeEngine : shogi::Engine` と `search` を実装 |
| component aggregation | 達成 | `RootScorer` / `PriorProvider` を `WeightedFusion` で統合（test_aggregation） |
| deterministic mode | 達成 | randomizer=0 の完全決定論、固定seed、Strict（test_randomizer_zero・test_fixed_seed） |
| tests | 達成 | `tests/merry_slime_engine_test.cpp` の9テスト |
| doc/ai | 達成 | 本文書 |
| MerrySlimeEngine が既存 Engine/Runtime 境界だけで対局可能 | 依存待ち | `shogi::Engine` 境界は満たす。Runtime への登録と対局実行の結線は未確認 |
| SearchLimits と InferenceStopPolicy の adapter | 依存待ち | `con` 停止には反復深化ごとの根スコアが必要（探索 v2） |
| confidence 算出を version 付きで定義 | 達成 | `DecisionConfidenceConfig::version` と設定 hash |
| `inf` で外部 cancel 可能な契約 | 達成 | `request_cancel` は時間上限なしでも有効（test_cancel_and_strict） |
| 評価成分の scale/calibration の定義 | 達成 | 上の表。実測校正は別途 |
| root randomizer を探索本体から分離 | 達成 | 最終選択層（`NearBestRandomizer`）だけで使用 |
| strict deterministic benchmark mode | 依存待ち | Strict は時間上限を無視する。固定局面 benchmark は後続 |
| 探索 heuristic を feature flag で ablation 可能に | 依存待ち | TT・ordering 等は未実装 |
| Dataset Registry へ生成元・対戦相手・設定 hash を記録 | 依存待ち | 設定 hash は作成済み。Registry 連携は別 Issue |
| train/validation/benchmark/league_eval の混入防止テスト | 依存待ち | Dataset Registry 連携の後 |
| policy/value/calibration/opening/search params の独立 version 管理 | 達成 | 各版を設定 hash に含める（test_version_hash） |
| 固定局面 benchmark とリーグ A/B 昇格ゲート | 依存待ち | 後続段階 |
| 採用する公開手法ごとの provenance・license・benchmark 証跡 | 該当なし | 現時点で採用した公開手法は0件 |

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
- `telemetry()` が停止理由・設定 hash・randomizer 発動の有無・確信度を返します。

## 部品版の独立管理

`policy_version`・`value_version`・`opening_version`・`search_version`・`calibration_version` を個別に設定し、いずれも設定 hash に含めます。1つだけ変えても hash が変わるため、学習・対局データから「どの部品の版か」を追跡できます。v1 では版の値を記録するだけで、各版の実体（ML重み等）は後続段階です。

## decision_confidence（version 付き）

停止判定に使う確信度は、根の1位と2位の統合スコア差から求めます（`estimate_decision_confidence`、純粋関数）。

- 確信度 = clamp((1位 − 2位) / `saturation_gap`, 0, 1)。
- 2位が無い（合法手が1つ）時は確信度 0 で、停止を許可しません（保守的な既定）。
- 停止を許可するのは、完了深さが `min_depth` 以上かつ確信度が `stop_threshold` 以上の時だけです。最低深さ未満では差が大きくても停止しません。
- 算出版 `confidence.version`・`saturation_gap`・`stop_threshold`・`min_depth` は設定 hash に含めます。
- 既定値 `min_depth = 3`・`saturation_gap = 1.0`・`stop_threshold = 0.8` は仮の値（#16）で、固定局面と対局の実測で校正します。
- この確信度は `decision_confidence`（手の決定が変わりにくい確度）です。ML の evaluation 信頼度や部品ごとの confidence とは別概念です。
- `con` 停止（既存 `InferenceStopPolicy` への接続）は未実装です。

## テスト

`tests/merry_slime_engine_test.cpp`: 部品差し替え、統合、randomizer=0 の再現性、固定 seed の再現性と同等集合内選択、明確差での不発、cancel・時間上限・Strict、不正設定、確信度の算出・最低深さ・2位なし・不正設定、部品版による設定 hash の変化。

## 未達（後続）

次は #16 の後続段階または依存先の Issue で扱い、本 v1 では実装していません。

- TT・静止探索・探索 heuristics の feature flag（依存: 番号未確認）
- `con` 停止の `InferenceStopPolicy` への接続（依存: 番号未確認。反復深化ごとの根スコアが必要）
- MLモデル（ML value / policy）の接続（依存: 番号未確認）
- 定跡実体（OpeningProvider）（依存: 番号未確認）
- Dataset Registry 連携（生成元・対戦相手・設定 hash の記録、train/validation/benchmark/league_eval の混入防止）（依存: 番号未確認）
- 固定局面ベンチ・リーグ A/B 昇格ゲート（依存: 番号未確認）
