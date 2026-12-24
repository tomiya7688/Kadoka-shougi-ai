# 賢者メリースライム Engine 骨格 v1

- 目的: 評価・事前確率などの部品を交換可能に統合する最小Engine骨格と、randomizer=0の決定論経路の仕様を定めます。
- 状態: v1 骨格（Issue #16）。基本完了条件と依存の無い追加部品を達成し、残りは後続段階です（後述）。
- 最終確認日: 2026-12-24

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

## decision confidence v1（追加）

`evaluate_decision_confidence`（`tools/merry_slime/include/kadoka/merry_slime/decision_confidence.hpp`）は、根候補の探索結果の特徴から確度（0..1）と con 停止の可否を返す純粋関数です。探索や評価に依存せず、版は `decision_confidence_v1` です。

- 停止の条件: 完了深さが最低深さ以上、2位も同じ深さまで完了、連続安定が2深さ以上、不安定要因なし、確度が停止閾値以上。すべて満たす時だけ `may_stop` が真になります。
- 単発の score 差では止めません。gap は2位が完了している時だけ使います。
- 既定値（すべて仮の値で、実測後に定義します。Issue #16）: 最低深さ 4、gap 200cp で満点、連続安定 3 深さで満点、PV 一致 6 手で満点、変動 100cp で半減、重み 0.35 / 0.25 / 0.2 / 0.2、失敗1回 10% 減点（上限 30%）、不安定要因 20% 減点、停止閾値 0.8。
- 退けた案: 単一の自信値を ML に任せる案は、停止理由を説明できず、学習データとの切り分けもできないため退けました。gap だけで止める案は、片方だけ浅い比較で高い確度を作るため退けました。

## 追加完了条件の対応（#16 の継続）

| 完了条件 | 状態 | 根拠・既定値 |
| --- | --- | --- |
| MerrySlimeEngine が既存 Engine/Runtime 境界だけで対局可能 | 部分達成 | `shogi::Engine` を実装。Runtime 接続の試験は後続（Issue #16） |
| SearchLimits と InferenceStopPolicy の adapter | 後続 | 既存 `SearchLimits` は受けるが、InferenceStopPolicy への接続は TT・時間管理の後に行う（Issue #16） |
| confidence 算出を version 付きで定義 | 達成（v1） | `decision_confidence_v1`。上記の既定値 |
| `inf` で外部 cancel 可能な契約 | 達成 | `request_cancel()` は time 上限が無くても必ず受け付けます |
| 評価成分の scale/calibration を定義 | 達成 | 各入力の `scale` で割り、`calibration_version` を設定 hash に含めます |
| root randomizer を探索本体から分離 | 達成 | randomizer は `MoveSelector` 層だけにあり、探索本体は乱数を使いません |
| strict deterministic benchmark mode | 達成 | `DeterminismLevel::Strict` は時間上限を無視し、単一スレッドで動きます |
| 探索 heuristic を feature flag で ablation 可能 | 後続 | TT・ordering 等の探索 heuristic の実装後に行う（Issue #16） |
| Dataset Registry へ生成元・対戦相手・設定hash を記録 | 後続 | Dataset Registry 連携は #16 の後続段階。設定 hash は `config_hash()` で得られます |
| train/validation/benchmark/league_eval の混入防止テスト | 後続 | Dataset Registry の role 分離に依存するため、この段階では作りません（Issue #16） |
| policy/value/calibration/opening/search params の独立 version 管理 | 部分達成 | `calibration_version` と部品名・版を設定 hash に含めます。他の版の分離は後続（Issue #16） |
| 固定局面 benchmark とリーグ A/B 昇格ゲート | 後続 | 学習・リーグ・対局評価に依存するため作りません |
| 採用する公開手法ごとの provenance・license・benchmark 証跡 | 該当なし（v1） | v1 では公開手法を採用していません。採用時に `METHOD_PORTING_PROVENANCE.md` の形式で記録します |

## 未達（後続）

TT・静止探索・confidence の con adapter（InferenceStopPolicy への接続）・MLモデル接続・定跡実体・Dataset Registry 連携・ベンチ昇格ゲートは #16 の後続段階です。
