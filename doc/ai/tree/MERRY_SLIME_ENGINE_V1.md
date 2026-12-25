# 賢者メリースライム Engine 骨格 v1

- 目的: 評価・事前確率などの部品を交換可能に統合する最小Engine骨格と、randomizer=0の決定論経路の仕様を定めます。
- 状態: v1 骨格（Issue #16）。時間・推論回数・確信度による停止まで接続しました。残りは後続段階です（後述）。
- 最終確認日: 2026-12-20

## 要約

`MerrySlimeEngine` は `Engine::search(Position, SearchLimits)` を実装し、根の合法手ごとに複数の `RootScorer`（と任意の `PriorProvider`）の出力を既存の `WeightedFusion` で統合します。最終選択は既存の `ArgmaxSelector`（randomizer=0）または `NearBestRandomizer`（randomizer>0）が担い、探索本体はランダム化しません。合法性は Core（`generate_legal_moves`）を正本とします。

## 境界

| 境界              | 役割                                         | v1 の実体                                                                                                           |
| --------------- | ------------------------------------------ | ---------------------------------------------------------------------------------------------------------------- |
| `RootScorer`    | 候補手を評価し scale/weight/confidence 付きの統合入力にする | `AlphaBetaScorer`（既存 `Evaluator` + `AlphaBetaSearch`）。ML/NNUE value は `NnueValuePrior`（PriorProvider）として実装済み（下記） |
| `PriorProvider` | 定跡・ML policy 由来の候補 prior を返す               | I/F のみ。実体は未実装（#16 後続段階）                                                                                          |
| `ScoreFusion`   | scale 正規化と weight×confidence による統合         | 既存 `WeightedFusion`                                                                                              |
| `MoveSelector`  | 最終選択                                       | 既存 `ArgmaxSelector` / `NearBestRandomizer`                                                                       |

Expert・Novelty・Scout 等の専門AIは main に実体がありません。`RootScorer` / `PriorProvider` を実装する差し替え部品として接続する予定で、実体は #16 の後続段階で扱います。

## 統合と正規化

各入力の値は `scale` で割って共通の単位（歩1枚が約1.0）へ正規化し、`weight × confidence` で加重平均します。値が空の入力は統合から外れ、全入力が空の候補は候補から除きます。`calibration_version` と部品名は設定 hash に含め、統合方式を追跡できます。

## SearchLimits の受け方

- `depth_limit`: 設定の深さとの小さい方を使います。
- `node_limit`: 候補ごとのノード上限との小さい方を使います。
- `time_limit`: 候補ごとに `SearchStopGate` で確かめ、超過なら評価済みの候補だけで選びます。1つも無ければ合法手の決定的先頭です。Strict では無視します。負の値は 0 として扱います。
- 推論回数上限（`MerrySlimeConfig::inference_limit`）と確信度停止（`confidence_stop`）は設定で任意に有効にします。どちらも停止時は評価済みの候補だけで選びます（時間上限と同じ扱いです）。
- 外部 cancel: `request_cancel()` が常に有効です（`inf` でも受け付けます）。

## SearchLimits と InferenceStopPolicy の接続（Issue #16）

`SearchStopGate`（`tools/merry_slime/include/kadoka/merry_slime/stop_gate.hpp`）が `SearchLimits::time_limit` と `StopRuleConfig`（推論回数上限・確信度停止）を `ai_package::InferenceStopPolicy` へ写します。候補を評価する前に `check(推論回数, 確信度)` を呼び、停止なら種別に応じて `stop_reason` を記録して打ち切ります。停止理由は次のとおりです。

| 種別   | stop_reason       | 判定                                                                                |
| ---- | ----------------- | --------------------------------------------------------------------------------- |
| 時間   | `time_limit`      | `SearchLimits::time_limit`（budget）。時計は `steady_millisecond_clock()` で、テストでは差し替えます |
| 推論回数 | `inference_limit` | 評価を試みた候補数が `inference_limit` に達したら停止します                                           |
| 確信度  | `confidence`      | 確信度が `threshold` 以上で `consecutive_checks` 回連続したら停止します                             |

有効な条件が1つも無ければ判定器を作らず、常に継続します。

### 確信度の接続（confidence adapter）

確信度は `confidence::DefaultConfidenceScorer`（v1式、`kDefaultConfidenceVersion`）で計算します。評価済み候補の現状から次の根拠だけを作ります。

- `search_depth`: 設定の探索深さ（常に利用できます）。
- `candidate_gap_cp`: 評価済み候補が2件以上のとき、最善と次点の統合値の差を cp 相当（×100）へ換算した値。

このため、確信度は深さだけでは `depth / (depth + 8)` になります（深さ2なら0.2）。閾値をこれより低くすると、候補評価の前に停止して合法手の先頭を返します。閾値は探索の状況に合わせて設定してください。確信度は時間に依存しないため、Strict でも停止判定は決定論的です。

### 設定hashへの反映

`config_hash()` は推論回数上限・確信度停止の閾値と連続回数・確信度計算式の版（`confver=v1`）を含みます。版や停止条件を変えると hash も変わります。

- `node_limit` と `depth_limit` は従来どおり設定の予算との小さい方を使います。

## randomizer と決定論モード

- `randomizer = 0`: 最高点（同点は先頭）を選ぶ完全決定論です。seed に依存しません。
- `randomizer > 0`: 最高点から `near_best_threshold` 以内の同等集合の中だけで確率選択します。明確な差では不発です。
- seed は設定から注入し、呼び出しごとに seed から乱数源を作り直すため、同じ入力・同じ seed なら同じ手になります。
- `DeterminismLevel::Logical`: 同一 build・同一設定で同一結果。`Strict`: 時間上限を無視する検証用です。v1 は単一スレッドです。
- `telemetry()` が停止理由・設定 hash・randomizer 発動の有無を返します。

## テスト

`tests/merry_slime_engine_test.cpp`: 部品差し替え、統合、randomizer=0 の再現性、固定 seed の再現性と同等集合内選択、明確差での不発、cancel・時間上限・Strict、不正設定。

## NNUE風 value（PriorProvider 実体）

`tools/merry_slime/.../nnue_value_prior.hpp`: 小さい単層NNUE風value（CPU・float）。特徴量は手番側視点の盤（相対色2×駒種14×81マス）と持ち駒（2×7）で、clipped ReLU の後に出力重みで内積します。`NnueWeights::load`（テキスト形式 `KMNNUE1 <hidden>`）で重みを読み込みます。学習は行いません。`NnueValuePrior` は着手後の局面の評価を符号反転して根視点の `FusionInput` にします。加算順が固定のため、同一build・同一入力で同じ値です。テストは `tests/merry_slime_nnue_prior_test.cpp`（往復・不正入力・再現性）です。Expert・Novelty・Scout の実体は main に無く、Issue #16 の後続段階です。

## 停止判定の検査

`tests/merry_slime_stop_gate_test.cpp`: 上限なしで常に継続すること、時間上限が時間停止として働くこと（9msで継続・10msで停止）、負の上限が即時停止になることを、偽の時計で確かめます。

## テスト（停止条件）

`tests/merry_slime_stop_gate_test.cpp` は推論回数停止（2で継続・3で停止）、確信度の連続判定（欠損で連続が途切れること）、規則なしで継続することを確かめます。`tests/merry_slime_engine_test.cpp` は推論回数上限で評価候補が3件になること、確信度停止で候補評価前に止まり合法手の先頭に戻ること、不正な上限・閾値が拒否されること、設定hashが停止条件で変わることを確かめます。

## 未達（後続、Issue #16）

- 確信度の根拠は現状「深さ」と「最善・次点差」だけです。政策エントロピー・engine disagreement・結果整合度などの根拠は、利用側の算出器が揃った後段で追加します（#16）。
- NNUE重みの学習と配布（#16）。
- TT・静止探索（#16）。
- MLモデル接続・定跡実体（PriorProvider の実体）・Expert/Novelty/Scout の差替え部品（#16）。
- Dataset Registry 連携・ベンチ昇格ゲート（#16）。
