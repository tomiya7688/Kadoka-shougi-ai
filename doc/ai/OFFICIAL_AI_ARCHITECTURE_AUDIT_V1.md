# 過去公式AI実装アーキテクチャ監査 v1

- 目的: Issue #382 に基づき、既存の公式AI実装と共有部品の責務を読み取りで監査し、Objective / Stateful / Search / Learning / System の5分類へ割り当てます。
- 状態: 監査文書（提案）。承認: 未承認（主担当の判断待ち）
- 最終確認日: 2026-12-25
- 関連: [αβ探索 v1](tree/ALPHA_BETA_SEARCH_V1.md)、[ダイナミックマシン v1](tree/DYNAMIC_MACHINE_V1.md)、[ノットマイナス v1](tree/NOT_MINUS_V1.md)、[酒酔いアメーバ v1](SAKEYOI_AMEBA_V1.md)、[鳴 v1](MEI_PROMOTION_V1.md)、[シーソー v1](SEESAW_V1.md)、[ロム v0](ROM_DISENGAGEMENT_V0.md)、[かたいやつ用 BadMoveEvaluator](katai_yatsu/BAD_MOVE_EVALUATOR_V1.md)、[Preset と公式 AI の契約](PRESET_CONTRACT_V1.md)、[AIリーグRating Store v1](LEAGUE_RATING_STORE_V1.md)

## 要約

過去の公式AI（`tools/` 配下の実装）を読み取りで監査し、各構成要素を次の5分類のどれか1つ（主 identity）に割り当てました。

- A Objective: 候補手の採点・選択の特殊な仕様（SpecialtyObjective、Selector 系、Fusion の利用者）。
- B Stateful: 一局内または対局をまたぐ状態（EpisodeState、永続プロファイル）。
- C Search: 探索アルゴリズムそのもの（αβ、UCT/PUCT、Pure 系の探索、Risk Search）。
- D Learning: 学習ループ、学習データ、学習の登録（Trainer、Dataset、Recipe、Checkpoint、Relabel）。
- E System: 複数部品を束ねる系統（リーグ、Preset、レーティング、ベンチマーク、外部 backend）。

監査の結果、共有部品は次の3点が重要です。

1. 既存の共有部品は十分に存在します（Evaluator、MoveSelector、ScoreFusion、RiskSearch、DatasetRegistry、CheckpointManager、RatingStore、PresetCatalog など）。新しい公式AI向けに再実装する必要はありません。
2. Issue #382 が挙げた共有契約のうち、`CandidateSelector`、`SearchEvidence`、`LeagueDBSnapshot` 読み取り、永続 Context の寿命、`ValueDistribution` は**リポジトリに存在しません**（未実装）。
3. Trainer は3系統（C++ `reference_trainer`、C++ `trainer_v1`、Python `learning_core/trainer.py`）あり、統合は未決定です。

本文書は監査と分類だけを定めます。既存の C++ / Python は変更しません。

## 目的と非目的

### 目的

- 過去公式AIと共有部品について、主 identity に基づく分類と責務を明確にする。
- 後続の候補（#399、#401、#402〜#436 など）が前提とする分類の共通の土台を作る。
- 共有契約の不足（未実装）と重複（同じ役割の部品が複数ある箇所）を一覧にする。

### 非目的

- 既存コードの変更、リファクタ、名前の変更（本監査は読み取りと文書だけ）。
- 個々の AI の強さ・棋力の評価。
- Trainer 統合や契約の実装（後続 Issue で扱う）。
- 承認。承認は主担当だけが記入します。

## 対象と方法

### 対象

- `tools/` 配下の公式 AI と共有部品のヘッダ（`include/` の宣言と責務コメント）。
- 対応する設計書（`doc/ai/`、`doc/training/`）。
- 公式 AI の識別（`preset_catalog` の `OfficialAiCatalog`）。

### 方法

- 宣言（class / struct）と責務コメントを読み取り、責務と依存を確認した。
- 学習の有無は、Issue #382 の意図に従って判定した（下の「学習の判定」）。
- 実装の正しさ、テストの有無、性能は対象外。

## 学習の判定

Issue #382 の意図に従い、「機械学習か」ではなく次の問いで判定します。

- **学習あり**: 対局結果や経験によって、振る舞いや数値（重み・確率・評価）が変わる仕組みを持つ。例: 重みを対局評価で更新する最適化、データ生成から学習、昇格までのループ。
- **学習型（推論のみ）**: 学習済みモデルを固定して読み込むだけ。学習の仕組みはオフラインの Trainer 側にある。AI の identity がモデルなら、主分類は D とし、推論部品は A/C の部品として扱う。
- **学習なし**: 固定の式、固定の重み、探索の規則だけで動く。

判断が割れる箇所は「判断保留」と書き、主担当の判断に回します（後述の未解決事項）。

## 分類の規則

- 1つの構成要素は、主 identity の1分類だけを持ちます（primary class）。副次的な役割は備考に書きます。
- 共有部品は、所在と責務を1行で示し、利用側は composition で使います（再実装しない）。
- 分類の根拠は、Issue #382 の分類表（A〜E）と、ヘッダの責務コメントです。

## 分類表（共有部品）

| 構成要素                                                                                             | 所在                                                  | 主な責務                    | 主分類            | 備考                                                                                    |
| ------------------------------------------------------------------------------------------------ | --------------------------------------------------- | ----------------------- | -------------- | ------------------------------------------------------------------------------------- |
| `Evaluator`、`MaterialEvaluator`、`WeightedEvaluator` と評価項                                         | `tools/alpha_beta`                                  | 局面を整数の評価値にする            | C              | 探索の基盤。評価の中身は A の Objective から差し替え可能にする                                                |
| `AlphaBetaSearch`                                                                                | `tools/alpha_beta`                                  | αβ探索で最善手と PV を返す        | C              | Tier 0 の共通基盤（#206）                                                                    |
| `TreeSearchStrategy`、`UctStrategy`、`PuctStrategy`                                                | `tools/tree_strategy`                               | 木探索の選択規則                | C              | generic な探索戦略                                                                         |
| `RiskSearchStrategy`、`WorstCaseStrategy`、`CvarStrategy`                                          | `tools/risk_search`                                 | 最悪・CVaR によるリスク探索        | C              | generic Risk Search。再実装禁止                                                             |
| `PureBestFirstSearchEngine`、`FlatMonteCarloEngine`、`PureAnnealingEngine`、`PureTabuSearchEngine`  | `tools/pure_*`                                      | 単独の探索アルゴリズム             | C              | 公式個体は設定とモデルで固定する                                                                      |
| `PopulationSearch`                                                                               | `tools/population`                                  | 個体数の式に基づく探索             | C              | Population の探索部                                                                       |
| `PureTree`                                                                                       | `tools/pure_tree`                                   | 木の永続形式と読み込み             | D（判断保留）        | 永続形式が identity。#197 の model/training 寄りに見える                                           |
| `MoveSelector`、`ArgmaxSelector`、`TopKSelector`、`FallbackSelector`、`NearBestRandomizer`           | `tools/move_selector`                               | スコア付き候補から1手を選ぶ          | A              | Selector 系の共通 I/F。#382 が求める `CandidateSelector` と役割が近いが、入力は `ScoredMove` の列（後述の未解決事項） |
| `NotMinusSelector`                                                                               | `tools/not_minus`                                   | 候補をシャッフルし、0 境界で即時採用する   | A              | Selector family（#358）                                                                 |
| `ScoreFusion`、`WeightedFusion`                                                                   | `tools/score_fusion`                                | 複数スコアを1つに融合する           | A              | generic Score Fusion。再実装禁止                                                            |
| `SpecialtyObjective`、`PieceSymmetryObjective`、`FlowObjective`、`SeesawObjective`                  | `tools/specialty`                                   | 特殊な採点（Objective）の共通骨組み  | A              | #378 の土台                                                                              |
| `EpisodeState`（`FlowStateV` を含む）                                                                 | `tools/specialty`                                   | 一局内の状態                  | B              | 対局をまたがない。永続プロファイルと混ぜない                                                                |
| `RomObjective`、`RomEngine`                                                                       | `tools/rom`                                         | ROM スコアを返す              | A              | `SpecialtyObjective` を使う                                                              |
| `MinimaxRegretCriterion`、`ExpectedRegretCriterion`、`CvarRegretCriterion`、`RobustRegretCriterion` | `tools/minimax_regret`                              | シナリオ行列から手を選ぶ基準          | A              | 選択基準。シナリオ生成は E のベンチマーク側                                                               |
| `BoardDeltaEvaluator`、`DynamicMachine`                                                           | `tools/dynamic_machine`                             | 着手前後の盤面変化量で手を選ぶ         | A              | #359/#360 が共有する BoardDelta の元。共有化はまだ（後述）                                              |
| `BadMoveEvaluator`、`RuleBasedBadMoveEvaluator`                                                   | `tools/bad_move_evaluator`                          | 悪手の度合いを評価する             | D（判断保留）        | Issue #382 は「かたいやつ = C/D」。source of truth はかたいやつ側                                     |
| `BadMoveLabel`、`BadMoveThresholds`                                                               | `tools/bad_move_label`                              | 悪手の教師ラベルを作る             | D              | 悪手ラベルの閾値は AI ごとに決める（D-45）                                                             |
| `BlameAssignment`（`BlameConfig`、`CollapseEvent`）                                                 | `tools/blame`                                       | 崩れの原因配分                 | D              | かたいやつの教師生成側                                                                           |
| `MistakeCollector`                                                                               | `tools/mistake_collector`                           | 失敗局面の収集                 | D              | 学習データの入口                                                                              |
| `Trainer`、`LinearSgdTrainer`                                                                     | `tools/reference_trainer`                           | 参照用の学習器                 | D              | 3系統の Trainer の1つ（重複、後述）                                                               |
| `TrainerV`                                                                                       | `tools/trainer_v1`                                  | 学習器 v1                  | D              | 3系統の Trainer の1つ（重複、後述）                                                               |
| `learning_core/trainer.py` の `train`、`save_checkpoint`、`load_checkpoint`                         | `tools/learning_core`                               | Python 側の学習ループとチェックポイント | D              | 名前の `PolicyValueModel` 等は見当たらない（後述）                                                   |
| `CmaEsOptimizer`、`PureCmaEsEngine`、`LinearFeatureEvaluator`                                      | `tools/pure_cma_es`                                 | CMA-ES で重みを求め、固定重みで指す   | D（最適化）/C（指す部分） | 重みを対局評価で求める。学習ありの判定                                                                   |
| `AutoTuning` の `RandomSearchStrategy`、`GridSearchStrategy`                                       | `tools/auto_tuning`                                 | パラメータ探索                 | D              | 学習あり（評価結果で設定を選ぶ）                                                                      |
| `ThompsonSamplingEngine`、`ThompsonSelector`                                                      | `tools/pure_thompson`                               | 結果に基づく選択                | D（判断保留）        | 経験で選択が変わる。オンラインの学習と見なすかは主担当の判断                                                        |
| `DatasetRegistry`、`DatasetTransformer`、`DatasetTransformerPipeline`                              | `tools/dataset_registry`                            | データの登録・変換・再現            | D              | 学習データの共通部品                                                                            |
| `DatasetSplitter`                                                                                | `tools/dataset_split`                               | 学習・検証の分割                | D              |                                                                                       |
| `TrainingTemplateRegistry`、`ParserRegistry`、`RecursiveTrainingImporter`                          | `tools/training_recipe`、`tools/training_parser`     | 学習の雛形、棋譜の取り込み           | D              | Recipe と取り込み                                                                          |
| `RelabelBatchFileStore`                                                                          | `tools/relabeler`                                   | 再評価ラベルの保存               | D              |                                                                                       |
| `CheckpointManager`、`CheckpointStore`                                                            | `tools/checkpoint_manager`、`tools/checkpoint_store` | チェックポイントの保存と互換判定        | D              | Registry 系                                                                            |
| `LocalModelRegistry`、`ModelHubTrustStore`                                                        | `tools/model_registry`                              | モデルの登録と信頼               | D              | Registry 系。秘密・権限は別管理                                                                  |
| `ParticipantRegistry`、`ChampionGateHistory`                                                      | `tools/kadoka_best`                                 | 参加者の登録、昇格ゲートの履歴         | E              | 系統の管理                                                                                 |
| `RatingStore`、`RatingSnapshot`                                                                   | `tools/ai_league`                                   | レーティングの保存               | E              | リーグの共有部品                                                                              |
| `MatchScheduler`、`MatchResultStore`                                                              | `tools/ai_league`、`tools/match_result_store`        | 対局の割当と結果の保存             | E              |                                                                                       |
| `PresetCatalog`、`OfficialAiCatalog`                                                              | `tools/preset_catalog`                              | 公式 AI と Preset の登録      | E              | 公式 AI 識別の正本                                                                           |
| `OneGenerationRunner`                                                                            | `tools/official_runner`                             | 1世代の実行                  | E              |                                                                                       |
| `OpeningProvider`、`InMemoryOpeningProvider`                                                      | `tools/opening_provider`                            | 定跡・開始局面の供給              | E（判断保留）        | 対局の外部入力。B にするかは主担当の判断                                                                 |
| `FearLab`（`CourageAblation`、`FearBenchmark`）                                                     | `tools/fear_lab`                                    | 比較ベンチマーク                | E              | 系統の比較                                                                                 |
| `SakeyoiEngine`（酒酔いアメーバ）                                                                         | `tools/population`                                  | 個体数の差を評価して指す            | A              | #325。学習型の変種は `ForecastModel` を使う                                                      |
| `LearnedPopulationEvaluator`、`ForecastModel`                                                     | `tools/population`                                  | 学習済みの予測で評価する            | D（推論）/学習型      | 推論だけなら学習型（上の判定）。学習は別の Trainer 側                                                       |
| `UserModelE2E`（`LinearModelEngine`、`FirstLegalEngine`）                                           | `tools/user_model_e2e`                              | 利用者モデルの接続確認             | 対象外            | 検証用。公式 AI ではない                                                                        |

## 過去の公式AIの分類

| 公式AI（Issue）          | 実装の所在                                | 主分類             | 学習の有無           | 根拠                                 |
| -------------------- | ------------------------------------ | --------------- | --------------- | ---------------------------------- |
| 酒酔いアメーバ（#325）        | `tools/population`（`SakeyoiEngine`）  | A               | 学習型の変種のみ（推論）    | 個体数の差を評価する Objective               |
| 鳴（Promotion 特化）      | `tools/mei_promotion`                | A               | なし（決定はルール）      | 成りの Objective と選択                  |
| シーソー                 | `tools/specialty`（`SeesawObjective`） | A               | なし              | 対称性の Objective                     |
| ロム（メタルスライム）          | `tools/rom`（`RomObjective`）          | A               | なし              | `SpecialtyObjective` 利用            |
| ノットマイナス（#358）        | `tools/not_minus`                    | A               | なし              | Selector family                    |
| ダイナミックマシン（#359/#360） | `tools/dynamic_machine`              | A               | なし              | BoardDelta と選択方向                   |
| 純粋な探索系（pure\_\* 系）   | `tools/pure_*`                       | C               | なし              | 探索アルゴリズムの個体                        |
| 純粋 CMA-ES            | `tools/pure_cma_es`                  | D（最適化）と C（指す部分） | あり（重みの最適化）      | 対局評価で重みを求める                        |
| 悪手評価系（かたいやつ、#15 系）   | `tools/bad_move_*`、`tools/blame`     | D（判断保留）         | あり（学習データの生成と学習） | Issue は C/D。source of truth はかたいやつ |

## #378 SpecialtyObjective の対象と非対象

全AIを SpecialtyObjective へ統一しません（#382）。主分類ごとに次のとおり扱います。

| 主分類         | #378 への載せ方                                   | 理由                                            |
| ----------- | -------------------------------------------- | --------------------------------------------- |
| A Objective | 対象。`SpecialtyObjective::evaluate` で候補1手を採点する | 候補手の採点の特殊な仕様が identity                        |
| B Stateful  | 部分。Objective と `EpisodeState` を組にする          | 一局内の状態は `EpisodeState` が持つ。対局をまたぐ永続プロファイルは対象外 |
| C Search    | 非対象。Engine / SearchStrategy 側に置く             | 探索アルゴリズムそのものが identity                        |
| D Learning  | 非対象。Trainer / Recipe / Dataset 側に置く          | 学習ループが identity                               |
| E System    | 非対象。独立した Engine / Orchestrator に置く           | 複数部品の統合が identity                             |

- Selector 系（Random 系、猫の手、Median-Band、hejkrfikf、ノットマイナス）は `CandidateSelector` の側に置き、Objective 化しません。
- 分布値（`ValueDistribution`）は scalar の `ObjectiveResult` に圧縮しません。RiskPolicy の後で scalar にします（未実装。#382）。
- 永続情報（`PersistentProfile`、トラップネズミの OpponentProfile、ピピの Memory）は `EpisodeState` に入れません（未実装。#382）。

## 寿命の区分（Turn / Episode / Persistent）

Issue #382 の3寿命を次のように区別します。寿命の長い情報を短い寿命の型へ入れません。

| 寿命         | 単位  | 型と現状                                                                                             | 置く情報の例                  |
| ---------- | --- | ------------------------------------------------------------------------------------------------ | ----------------------- |
| Turn       | 1手  | `CandidateContext`（`tools/specialty`、候補1手の文脈）、`TurnContext`（`tools/rom`、ロムの1手の文脈）。共通の Turn 型は未実装 | 候補手、候補の後の局面、1手の一時的な計算結果 |
| Episode    | 1局  | `EpisodeState`（`tools/specialty`、仮想のみ）。採用された着手の後にだけ遷移する                                          | 一局内の状態（流れ、対称性の履歴など）     |
| Persistent | 複数局 | 未実装（`PersistentProfile` / Memory の共通型なし。#382）                                                    | 対局相手ごとの傾向、長期の記憶         |

- Persistent の情報は、Episode の開始時に読み取り専用の snapshot として渡します（書き込みは対局の終了時に別の経路で行う）。この規則は設計案で、実装と試験は未実装です（#382）。
- confidence が 0 のとき、Persistent の影響を受けない base engine と同じ結果になることを試験で確かめます（未実装。#382）。

## 共有契約の現状（Issue #382 の要求との対応）

| Issue #382 の要求                          | リポジトリの現状                                                                     | 状態                                  |
| --------------------------------------- | ---------------------------------------------------------------------------- | ----------------------------------- |
| `PolicyValueModel`                      | 名前の一致なし。学習側のモデルは `learning_core/models.py` にある                               | 未確認（対応の確定は主担当）                      |
| `FeatureEncoder`                        | 名前の一致なし。特徴量は `population` の forecast 特徴、`pure_cma_es` の `feature_values` に分散 | 未確定（統合は未実装）                         |
| `Trainer`                               | 3系統（`reference_trainer`、`trainer_v1`、`learning_core/trainer.py`）             | 重複あり。統合は未決定                         |
| `ScalingHarness`                        | 名前の一致なし。`learning_core/budget.py`、`device.py` が近い                            | 未確認                                 |
| `SearchIntegration`                     | 名前の一致なし。Evaluator と Selector の接続が近い                                          | 未確認                                 |
| `CandidateSelector`                     | `MoveSelector`（入力は `ScoredMove` の列）                                          | 一部。候補の生成と評価の provider を受ける I/F は未実装 |
| `SearchEvidence`                        | `alpha_beta::SearchResult` があるが、共通の型ではない                                     | 未実装（共通化が必要）                         |
| `LeagueDBSnapshot` の読み取り                | 名前の一致なし。`MatchResultStore`、`OpeningProvider` が近い                             | 未実装                                 |
| `BoardDelta` の共通計算                      | `BoardDeltaEvaluator`（`dynamic_machine`）                                     | 所在はあるが、他 AI からの共有は未確認               |
| 永続 Context（Turn / Episode / Persistent） | `EpisodeState` のみ。永続プロファイルは未実装                                               | 一部（Persistent は未実装）                 |
| `ValueDistribution`                     | なし                                                                           | 未実装                                 |

## 未解決事項（主担当の判断）

1. `PolicyValueModel`、`FeatureEncoder`、`ScalingHarness`、`SearchIntegration` の名前は、リポジトリに無い。Issue の名前と実体の対応を確定してください（仮の対応は上の表。#382）。
2. Trainer の3系統の統合（`reference_trainer`、`trainer_v1`、`learning_core/trainer.py`）。統合の要否と正本を決めてください（#382）。
3. `ThompsonSelector`、`PureTree`、`BadMoveEvaluator`、`OpeningProvider` の主分類。上では判断保留としました（#382）。
4. `CandidateSelector` の I/F（候補の生成・評価 provider・RNG・上限を受ける形）を新設するか、`MoveSelector` を拡張するか（#382）。
5. `SearchEvidence`、`LeagueDBSnapshot`、`ValueDistribution`、永続 Context は未実装です。後続 Issue で扱います（#382）。

## 検証

- 本文書は読み取りの結果です。既存の C++ / Python は変更していません。
- 文書の検査（`tools/check_docs.py`、`tools/check_links.py`、`tools/check_shortcuts.py`、整形）は作業の完了時に実行します。
- 本文書に仮の値はありません。数値の閾値は含みません。
