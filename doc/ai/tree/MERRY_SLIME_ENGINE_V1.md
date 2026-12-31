# 賢者メリースライム Engine 骨格 v1

- 目的: 評価・事前確率などの部品を交換可能に統合する最小Engine骨格と、randomizer=0の決定論経路の仕様を定めます。
- 状態: v1 骨格（Issue #16）。完了条件の一部を達成しました。ML・定跡・TT・静止探索・ベンチ昇格ゲートは後続段階です（後述）。
- 最終確認日: 2026-12-31

## 要約

`MerrySlimeEngine` は `Engine::search(Position, SearchLimits)` を実装し、根の合法手ごとに複数の `RootScorer`（と任意の `PriorProvider`）の出力を既存の `WeightedFusion` で統合します。最終選択は既存の `ArgmaxSelector`（randomizer=0）または `NearBestRandomizer`（randomizer>0）が担い、探索本体はランダム化しません。合法性は Core（`generate_legal_moves`）を正本とします。時間上限は既存の `InferenceStopPolicy`（時間停止）へ委ね、対局は既存の `run_headless_match`（Runtime経路）で行えます。

## 境界

| 境界 | 役割 | v1 の実体 |
| --- | --- | --- |
| `RootScorer` | 候補手を評価し scale/weight/confidence 付きの統合入力にする | `AlphaBetaScorer`（既存 `Evaluator` + `AlphaBetaSearch`）。ML/NNUE value は未実装（#16 後続段階） |
| `PriorProvider` | 定跡・ML policy 由来の候補 prior を返す | I/F のみ。実体は未実装（#16 後続段階） |
| `ScoreFusion` | scale 正規化と weight×confidence による統合 | 既存 `WeightedFusion` |
| `MoveSelector` | 最終選択 | 既存 `ArgmaxSelector` / `NearBestRandomizer` |
| `InferenceStopPolicy` | 時間上限の判定 | 既存（時間停止のみ有効）。確信度停止は根の反復深化が必要なため未接続（#16 後続段階） |
| `DatasetMetadata` | 探索由来データの出自 | 既存 `DatasetRegistry` の項目へ `make_dataset_provenance` で写す |

Expert・Novelty・Scout 等の専門AIは main に実体がありません。`RootScorer` / `PriorProvider` を実装する差し替え部品として接続する予定です。

## 統合と正規化

各入力の値は `scale` で割って共通の単位（歩1枚が約1.0）へ正規化し、`weight × confidence` で加重平均します。値が空の入力は統合から外れ、全入力が空の候補は候補から除きます。

## 版の独立管理

設定hashには次の版をそれぞれ独立に入れます。どれか1つを変えると hash が変わり、学習・対局データから追跡できます。

| 版 | 設定項目 | 既定値 | 対象 |
| --- | --- | --- | --- |
| calibration | `calibration_version` | `v1` | 統合方式 |
| policy | `policy_version` | `none`（未接続） | ML policy の重み |
| value | `value_version` | `none`（未接続） | ML/NNUE value の重み |
| opening | `opening_version` | `none`（未接続） | 定跡データ |
| search params | `search_params_version` | `v1` | 探索パラメータ |
| confidence | `ConfidenceEstimator` の版と閾値 | `decision_conf_v1` | 確信度の算出規則 |

設定 hash は SHA-256（`dataset::sha256_hex`、小文字64桁）で作り、Dataset Registry の `search_config_hash` と同じ形式にします。

重み更新（policy・value）と探索パラメータ変更を同じ版として扱わないための分離です。

## 確信度（decision confidence）

`ConfidenceEstimator` は完了した深さごとの要約（根の最善手・1位と2位の統合値）から、停止判断用の確信度を 0 以上 1 以下で求めます。版は `decision_conf_v1` です。

- 最低深さ（`min_depth`、既定2）未満、または候補が無い場合は 0 を返します。確信度停止は最低深さ未満では許しません。
- gap 項: 1位と2位の統合値差を `full_gap`（既定 1.0）で割り、0〜1 に丸めます。2位が無い場合は 0（安全側）です。
- 安定項: 最善手が末尾から連続して一致した深さ数を `required_stable_depths`（既定2）で割り、0〜1 に丸めます。
- 確信度は gap 項と安定項の小さい方です。単発の score 差だけでは高い値になりません。

`decision_confidence`（手の安定度）と、評価値の確からしさ・成分の信頼度は別概念として扱います。確信度停止に使うのは `decision_confidence` だけです。

## SearchLimits の受け方

- `depth_limit`: 設定の深さとの小さい方を使います。
- `node_limit`: 候補ごとのノード上限との小さい方を使います。
- `time_limit`: `to_stop_policy_config` で時間停止だけの `StopPolicyConfig` に写し、候補ごとに `InferenceStopPolicy::evaluate` で確かめます。超過なら評価済みの候補だけで選びます。1つも無ければ合法手の決定的先頭です。負の上限は 0 として扱います。Strict では無視します。
- 時間上限が無い（inf 相当）: 停止方針は作りません。外部 cancel だけで止まります。
- 外部 cancel: `request_cancel()` が常に有効です（`inf` でも受け付けます）。

## randomizer と決定論モード

- `randomizer = 0`: 最高点（同点は先頭）を選ぶ完全決定論です。seed に依存しません。
- `randomizer > 0`: 最高点から `near_best_threshold` 以内の同等集合の中だけで確率選択します。明確な差では不発です。
- seed は設定から注入し、呼び出しごとに seed から乱数源を作り直すため、同じ入力・同じ seed なら同じ手になります。
- `DeterminismLevel::Logical`: 同一 build・同一設定で同一結果。時間上限は有効です。`Strict`: 時間上限を無視する検証用です。v1 は単一スレッドです。
- `telemetry()` が停止理由・設定 hash・randomizer 発動の有無を返します。

## 出自（Dataset Registry）

`make_dataset_provenance` は生成元のモデル名（`merry_slime`）、生成元の版と `search_config_hash`（設定 hash）、対戦相手を `DatasetMetadata` の項目へ写します。role・created_at・license は呼び出し側が決めます。

## 対局（Engine/Runtime 境界）

`run_headless_match` に 2 つの `MerrySlimeEngine` を渡し、違法手が出ないことを確かめます。Engine 側に Runtime 専用の経路は持ちません。

## テスト

`tests/merry_slime_engine_test.cpp`: 部品差し替え、統合、randomizer=0 の再現性、固定 seed の再現性と同等集合内選択、明確差での不発、cancel・時間上限・Strict、不正設定、確信度の各条件、停止 adapter（時間上限の写し・inf 相当・負の上限）、版ごとの設定 hash、Strict の再現性、出自の検査、Runtime 経由の対局。

## 未達（後続）

次の項目は依存先が main に無いか、設計の別段階のため未達です。いずれも #16 の後続段階で扱います。

- ML/NNUE value・policy の実体（学習基盤との接続）。
- 定跡 `PriorProvider` の実体。
- 置換表（TT）・静止探索・PVS・aspiration（αβ v2、#217 の履歴付き局面契約が前提）。
- 根の反復深化と Root MultiPV（確信度停止の入力に必要）。確信度停止の接続もここに依存します。
- 探索ヒューリスティクスの feature flag（対象の探索手法が未実装のため）。
- 学習データの split 混入防止テスト（train/validation/benchmark/league_eval）。既存の Dataset Registry の検査に加えて、メリースライム由来データでの検査は後続です。
- 固定局面 benchmark と リーグ A/B 昇格ゲート（対局基盤の運用段階）。
- 採用する公開手法の provenance・license・benchmark 証跡: 採用した手法がまだ 0 件のため、現時点で記録すべき項目はありません。手法を採用する時に追加します。
