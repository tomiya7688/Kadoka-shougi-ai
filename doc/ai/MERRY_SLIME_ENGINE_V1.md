# 賢者メリースライム Engine 骨格 v1

- 目的: 評価関数・ML・定跡・探索を交換可能な部品として統合する、賢者メリースライムの最小 Engine 骨格（Issue #16）を定める
- 状態: v1 仕様（骨格の実装済み。定跡・ML・TT・静止探索・履歴つき千日手は未実装）
- 最終確認日: 2026-12-31
- 関連文書: [αβ探索 v1](tree/ALPHA_BETA_SEARCH_V1.md)、[Score Fusion v1](../training/SCORE_FUSION_V1.md)、[Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md)

## 要約

メリースライム v1 は、評価成分（`ScoreComponent`）を複数受け取り、その統合評価を既存の `alpha_beta::AlphaBetaSearch` の葉評価に使う単体 Engine です。根の各合法手を子局面ごとに探索して採点し、`RandomizerConfig` に従って最終手を選びます。randomizer は探索の中の枝選択には使わず、根の候補の最終選択だけに使います。`randomizer = 0`（`margin_cp = 0`）と固定 seed では同じ入力に同じ手を返します。

## 対象読者と使い方

Engine の組み立てを行う開発者向けです。成分を `std::shared_ptr<const ScoreComponent>` の配列で作り、`MerrySlimeConfig` と一緒に `MerrySlimeEngine` へ渡します。`Engine::search(position, limits)` で手を求めます。

## 要件

| 完了条件（Issue #16） | v1 の扱い |
| ---- | ---- |
| engine skeleton | 実装済み。`MerrySlimeEngine : shogi::Engine`（名前 `merry_slime`） |
| component aggregation | 実装済み。`ScoreComponent` の統合を `MerrySlimeEvaluator` が `ScoreFusion` の加重平均で行う |
| deterministic mode | 実装済み。`randomizer = 0` の決定論、`DeterminismMode::Strict` は時間制限と randomizer を禁じる |
| tests | 実装済み。`tests/merry_slime_engine_test.cpp`（`kadoka_merry_slime_engine_test`） |
| doc/ai | 本書 |

## 設計

### 構成

| 部品 | 役割 | 実装 |
| ---- | ---- | ---- |
| `ScoreComponent` | 成分の交換可能な境界。局面から評価値・尺度・重み・信頼度を返す | 抽象クラス |
| `EvaluatorComponent` | 既存の `alpha_beta::Evaluator` を成分として包む | 実装済み |
| `MerrySlimeEvaluator` | 成分を統合して cp にする。`alpha_beta::Evaluator` の派生 | 実装済み |
| `MerrySlimeEngine` | 根の採点と最終選択を行う Engine | 実装済み |
| `select_root_candidate` | 根の候補から randomizer 設定に従って 1 手を選ぶ | 実装済み |

### 評価値の統合（正規化の境界）

1. 各成分は `value_cp`（cp）、`scale_cp`（尺度）、`weight`（重み）、`confidence`（信頼度）を返します。
2. 統合は `score_fusion::WeightedFusion` で行います。成分ごとに `value / scale` を求め、`weight × confidence` の加重平均を取ります。
3. 統合値に `output_scale_cp`（既定 1000）を掛けて cp に戻し、詰みの範囲を超えないように丸めます。
4. 欠損（`value_cp` が `nullopt`）の成分は統合から外します。全成分が欠損なら中立の 0 を返します。

### 根の採点

1. 根が終局、または合法手が無い場合は指さずに返します。
2. 根の各合法手 `m` について、子局面 `c = root.after_move(m)` を求めます。
3. `c` が終局なら、Core の終局判定から詰み点を求めます。
4. `depth_limit = 1` なら `c` を統合評価します。それ以外は `c` を `depth - 1` の `AlphaBetaSearch` で探索します。
5. 子の評価値を反転して根の評価値にします。根の候補 `(m, score)` を合法手の順に集めます。

`node_limit` は根の 1 手あたりの探索ノード上限です。`time_limit` は全体の上限で、残り時間を子の探索へ渡します。時間上限に達したら残りの根手は評価せずに打ち切ります。1 手も採点できなければ合法手の先頭を返します（停止理由は `info` に書きます）。

### randomizer と決定論

- `margin_cp = 0`: 最善の候補の先頭を返します。乱数は使いません。
- `margin_cp > 0`: 最善から `margin_cp` 以内の候補を同等集合とします。集合が 1 つなら最善を返し、明確な差では乱数は働きません。複数なら `std::mt19937_64(seed)` から作った値の剰余で選びます。乱数は呼び出しごとに種から作り直します。
- `DeterminismMode::Logical`: 時間制限を許します。時間制限の有無で結果が変わり得ます。
- `DeterminismMode::Strict`: 時間制限を拒否し、`margin_cp` は 0 に限ります。

## 動作フロー

1. `search` は `depth_limit`（無ければ `default_depth`）を解決し、0 なら拒否します。
2. 根の終局判定と合法手の生成を行います。
3. 根の各合法手を採点します（時間上限を確かめながら）。
4. `select_root_candidate` で 1 手を選び、`SearchResult` に最善手・評価値（根の手番側 cp）・ノード数・深さ・`info` を入れて返します。

## インターフェース

- `kadoka::merry_slime::MerrySlimeEngine(components, MerrySlimeConfig)`
- `kadoka::merry_slime::ScoreComponent`、`EvaluatorComponent`、`ComponentScore`
- `kadoka::merry_slime::MerrySlimeEvaluator`
- `kadoka::merry_slime::select_root_candidate(candidates, RandomizerConfig)`
- 設定: `MerrySlimeConfig`（`default_depth` 既定 2、`output_scale_cp` 既定 1000、`randomizer`、`determinism`）

ビルド対象は CMake の `kadoka_shogi_merry_slime`（ライブラリ）と `kadoka_merry_slime_engine_test`（テスト）です。

## 失敗時・運用

- 不正な設定（成分が空・null、尺度・重み・信頼度の範囲外、`default_depth` 0、負の margin、Strict の randomizer）は `std::invalid_argument` で拒否します。
- 不正な制限（`depth_limit` 0、`node_limit` 0、Strict での時間制限）は `std::invalid_argument` で拒否します。
- 成分の評価値が不正な場合は、`ScoreFusion` の `std::invalid_argument` がそのまま伝わります。

## 検証

- `kadoka_merry_slime_engine_test`: 成分の統合（重み・欠損・全欠損・零重み）、尺度の正規化、評価関数の包み、同等候補の選択（margin 0 の先頭、明確な差で不発、同じ種の再現、種による分散）、`randomizer = 0` の先頭手、固定 seed の再現、既存 αβ との評価値一致（深さ 1 と 2）、Strict の拒否、不正入力、時間上限での合法手。

## 未実装（仕様不足または後続の Issue）

- 定跡（OpeningProvider）、ML の policy・value、ハンドクラフト評価の個別の接続（#16 の後段）
- 成分ごとの失敗の独立記録と、全成分失敗時の専門家単位の fallback（成分の失敗は現状 `nullopt` の欠損のみ）
- 履歴つき千日手・連続王手の判定（#217 の接続後）
- 終局の詰み・千日手以外の探索最適化（TT、静止探索、PVS、aspiration）と、hot path の仮想呼び出し・配列生成の削減
- confidence の算出、`SearchLimits` と `InferenceStopPolicy` の adapter、`inf` の外部 cancel 契約
- 根の 1 手ずつの探索はノード上限を手ごとに使うため、全体の総ノード数の上限は保証しない（仕様の確定は後続）
- 時間上限到達時の 2 段目の fallback（静的評価による選択）と、policy・定跡による fallback は未実装。現状は合法手の先頭
- Dataset Registry への生成元・設定 hash の記録、Kadoka Best manifest への登録、リーグ対局の接続
