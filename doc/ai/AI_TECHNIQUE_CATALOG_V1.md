# AI手法カタログと Strategy / Trainer 共通 I/F v1

- 目的: 兄弟ゲーム（Shougi / Othello / Mahjong / Chess / Tetris）で共有する AI 手法の分類と、Strategy / Trainer の共通 I/F を定めます。
- 状態: 設計案と先行実装（Issue #205）。承認: 未承認
- 最終確認日: 2026-12-28
- 関連: #205（親）、#208（Strategy / Trainer / Game Adapter 契約）、#209（Technique Manifest v1）、#210（探索ファミリ）、#211（学習ファミリ）、#212（不確実性）、#213（Routing / Orchestration）、#214（横断ベンチマーク）、#77（横展開 Review）、#4（Kadoka Best / 共通 AI Pool）

## 要約

この文書は、AI 手法を「Pure」「Reference」「Learning」の3分類に分け、各手法の役割と既存実装を表にします。あわせて、手法が実装する `Strategy`、学習を担う `Trainer`、ゲーム固有部分を閉じ込める `Game Adapter` の I/F を定めます。

- 共通化するのは手法の思想と I/F です。盤面表現・合法手生成・終局判定はゲーム側の Adapter に残します。
- 既存の `Engine` I/F（`Engine::search(const SearchRequest&)`、`SearchLimits`、`SearchResult`）と `ParticipantRegistry` は変更しません。Strategy は `Engine` の派生として包まれ、将来の I/F は既存の上に載ります。
- 「学習」は機械学習の有無では判定しません。対局結果または経験の記録で、次の対局の着手選択が変わる仕組みを持つものを Learning とします。
- 設計書です。Strategy / Trainer / Experience の共通 I/F は、依存の無い部分だけをヘッダのみで先行実装しました（`tools/ai_technique/include/kadoka/ai_technique/contract.hpp`、試験 `kadoka_ai_technique_contract_test`）。実装の内容と変更点は 4.8 に書きます。
- 軽量な代表手法（一様ランダム、1手読み、ミニマックス）は、将棋とオセロの Adapter で動作を確認しました（4.14）。
- `StrategyEngine`（`Engine` への接続）、製品向けの Game Adapter、学習の実測は依存先があるため未実装です（4.9）。

## 1. 目的と範囲

### 1.1 目的

- 手法（Alpha-Beta、MCTS、TD など）を、ゲームを越えて同じ契約で扱えるようにします。
- 各手法を Kadoka Best の共通 AI Pool へ登録できる形にします。
- 単体のベースラインと組み合わせ版を別個体として比べられるようにします。

### 1.2 範囲

- 対象: 手法の分類、手法カタログ、Strategy / Trainer / Game Adapter の I/F、既存 I/F との接続。
- 対象外: 個々の手法の実装（#210、#211 など）、Manifest の JSON Schema（#209）、リーグの対局運用（#323 系）、ゲーム固有の盤面・合法手の実装。

### 1.3 非目標

- 盤面表現や合法手生成を全ゲームで共通化しません。
- 「他ゲームで効いた」だけで手法を採用しません。移植先で A/B とリーグ評価をして決めます。
- 異なるゲームの rating や score を直接比べません。

## 2. 用語と分類規則

### 2.1 分類（3区分）

| 分類          | 意味                                               | 対局間の状態 | 学習ループ |
| ----------- | ------------------------------------------------ | ------ | ----- |
| `Pure`      | 手法そのもの。固定パラメータで動き、対局結果や経験で振る舞いが変わらない。            | なし     | なし    |
| `Reference` | 比較の基準として既定値で動かす手法。学習済みの固定モデルを使う場合も、再学習の仕組みを持たない。 | なし     | なし    |
| `Learning`  | 対局結果または経験（自己対局、リーグ対局、外部棋譜の記録）で、次の対局の振る舞いが変わる。    | あり     | あり    |

### 2.2 学習の判定規則

1. 判定は「対局結果または経験が、次の着手選択を変えるか」で行います。機械学習を使うかどうかでは判定しません。
2. 次の場合は Learning です。
   - 対局の結果から重みやパラメータを更新する。
   - 自己対局やリーグ対局の記録から教師データを作り、モデルを更新する。
   - 対局の経験（勝率、失敗例、対戦相手）から候補や対戦相手を選び直す。
3. 次の場合は Learning ではありません。
   - 探索の中だけで統計を使い、対局をまたいで保存しない（例: 1手の探索中の MCTS 木、Thompson sampling の一手内の抽選）。
   - 固定のデータで一度だけ学習して以後更新しない固定モデル（Reference）。
   - 乱数の種だけで候補順を変える手法（Pure）。
4. 固定モデルの学習と学習ループの区別は、Trainer の有無ではなく「checkpoint が対局結果から更新されるか」で決めます。
5. 同じ手法でも、持ち越しの有無で分類が変わります。Manifest の `kind` と `training_required` で明示します（4.11 の決定）。

### 2.3 層と役割

- `layer`（既存の Registry と同じ）: `raw`（学習済みモデル単体）、`integrated`（モデルと評価関数・補助特徴の統合）、`full`（探索・Orchestrator を含む完全なAI）、`any`（層を問わない部品）。
- `role`: `policy`、`value`、`q`、`search`、`evaluator`、`trainer`、`router`、`orchestrator`、`data`（学習データの生成・監査）のいずれか。

## 3. 手法カタログ

「既存の場所」は、リポジトリで確認したパスです。「未確認」は、既存実装を確認できなかったことを表し、「無い」とは書きません。確認は #210 と #211 の実装前に行います。

### 3.1 探索・古典系

| 手法                               | 分類                                     | 役割     | 既存の場所（確認済み）                                                                                | 子Issue |
| -------------------------------- | -------------------------------------- | ------ | ------------------------------------------------------------------------------------------ | ------ |
| Random / Weighted Random         | Pure                                   | policy | `tools/ai_technique` の `baselines.hpp`（一様のみ。重みつきは未実装）                                                                                        | #210   |
| Greedy / 1-ply                   | Pure                                   | search | `tools/ai_technique` の `baselines.hpp`                                                                                        | #210   |
| Minimax / NegaMax                | Pure                                   | search | `tools/ai_technique` の `baselines.hpp`（固定深さのミニマックス）                                                     | #210   |
| Alpha-Beta                       | Pure                                   | search | `tools/alpha_beta/include/kadoka/alpha_beta/alpha_beta_search.hpp`                         | #210   |
| Iterative Deepening              | Pure                                   | search | `tools/alpha_beta`（反復深化つき。[αβ探索 v1](tree/ALPHA_BETA_SEARCH_V1.md)）                         | #210   |
| Aspiration Window                | Pure                                   | search | 未確認（`tools/pure_tabu_search` の aspiration 基準は別の概念）                                         | #210   |
| Transposition Table              | Pure                                   | search | 未確認                                                                                        | #210   |
| Move Ordering / History / Killer | Pure                                   | search | 未確認                                                                                        | #210   |
| Expectimax / Chance-node         | Pure                                   | search | 未実装（Mahjong 向けの派生として #210 で作る）                                                             | #210   |
| MCTS / UCT                       | Pure                                   | search | `tools/tree_strategy/include/kadoka/tree_strategy/tree_search_strategy.hpp`（`UctStrategy`） | #210   |
| PUCT + Policy prior              | Pure（prior が固定）／Learning（prior が更新される） | search | 同上（`PuctStrategy`）                                                                         | #210   |
| Beam Search                      | Pure                                   | search | 未実装                                                                                        | #210   |
| Best-first / priority search     | Pure                                   | search | `tools/pure_best_first_search`                                                             | #210   |

### 3.2 評価・学習系

| 手法                             | 分類                            | 役割            | 既存の場所（確認済み）                                                          | 子Issue |
| ------------------------------ | ----------------------------- | ------------- | -------------------------------------------------------------------- | ------ |
| Handcrafted Evaluation         | Pure                          | evaluator     | `tools/alpha_beta`（固定の駒価値 `MaterialEvaluator`）                       | #208   |
| Linear / Logistic Evaluation   | Reference（固定）／Learning（ループ有り） | evaluator     | `tools/reference_trainer`（`LinearSgdTrainer`）                        | #211   |
| TD / TD(λ) / n-step Value      | Learning                      | value         | 未実装（`tools/training_recipe` に TemporalDifference の種類名のみ）             | #211   |
| Policy Network                 | Reference（固定）／Learning（ループ有り） | policy        | 未実装                                                                  | #211   |
| Value Network                  | Reference（固定）／Learning（ループ有り） | value         | 未実装（`tools/trainer_v1` は統計の更新器。ニューラルネットではない）                         | #211   |
| Q Network                      | Reference（固定）／Learning（ループ有り） | q             | 未実装                                                                  | #211   |
| Policy + Value                 | Reference（固定）／Learning（ループ有り） | policy, value | 未実装（`tools/training_recipe` に PolicyValue の種類名のみ）                    | #211   |
| Advantage-weighted Policy      | Learning                      | policy        | 未実装                                                                  | #211   |
| Offline RL / replay learning   | Learning                      | trainer       | 未実装（`tools/checkpoint_store`、`tools/checkpoint_manager` を後段で利用候補とする） | #211   |
| Distillation / Teacher-Student | Reference（固定）／Learning（ループ有り） | trainer       | 未実装                                                                  | #211   |
| Ensemble / Mixture of Experts  | Pure（重みが固定）／Learning（重みを更新）   | orchestrator  | 未確認                                                                  | #213   |
| Multi-task learning            | Reference（固定）／Learning（ループ有り） | trainer       | 未実装                                                                  | #211   |
| Curriculum learning            | Learning                      | trainer       | 未実装                                                                  | #211   |
| Self-play                      | Learning                      | data          | `tools/league_learning`（学習の契機と記録。自己対局の生成器は #211 で確認）                 | #211   |
| League learning                | Learning                      | data          | `tools/ai_league`、`tools/league_learning`                            | #211   |
| Population Based Training 的な競争 | Learning                      | orchestrator  | `tools/population`（個体の登録。競争の更新は未実装）                                  | #213   |
| Opponent modeling              | Learning                      | evaluator     | 未実装                                                                  | #212   |

### 3.3 不確実性・データ強化系

| 手法                                     | 分類                       | 役割           | 既存の場所（確認済み）                                                                   | 子Issue |
| -------------------------------------- | ------------------------ | ------------ | ----------------------------------------------------------------------------- | ------ |
| Ensemble disagreement                  | Pure（計測のみ）               | evaluator    | `tools/confidence_scorer`（確信度の算出）                                             | #212   |
| Uncertainty sampling / Active Learning | Learning                 | data         | `tools/priority_sampler`（優先順位付けの器。選択の更新は未実装）                                  | #212   |
| Confidence-based search allocation     | Pure（規則）                 | orchestrator | `tools/confidence_scorer`                                                     | #213   |
| Multi-engine Relabeling                | Pure（データ工程）              | data         | `tools/relabeler`、[Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md) | #212   |
| Replay + Relabel                       | Learning                 | data         | `tools/relabeler`（再評価の器）                                                      | #212   |
| Hard-example mining                    | Learning                 | data         | 未実装                                                                           | #212   |
| Hall of Fame / historical opponent     | Learning                 | data         | 未実装（`tools/population` は個体の登録に限る）                                             | #211   |
| Diversity-aware sampling               | Learning（経験で選ぶ）／Pure（一様） | data         | `tools/priority_sampler`                                                      | #212   |
| Source-rating weighted learning        | Learning                 | trainer      | 未実装（rating は `tools/ai_league` が持つ）                                           | #212   |
| 高 confidence データのランダム監査                | Pure（監査手順）               | data         | 未実装                                                                           | #212   |

### 3.4 統合・意思決定系

| 手法                                     | 分類                            | 役割            | 既存の場所（確認済み）                              | 子Issue |
| -------------------------------------- | ----------------------------- | ------------- | ---------------------------------------- | ------ |
| Raw Model                              | 分類は中身の手法に従う                   | policy, value | `layer: raw`                             | #208   |
| Integrated Model（学習モデル＋評価関数・補助特徴）      | 分類は中身の手法に従う                   | evaluator     | `layer: integrated`                      | #208   |
| Search-guided Model                    | 分類は中身の手法に従う                   | search        | `tools/tree_strategy`、`tools/alpha_beta` | #210   |
| Confidence Router                      | Pure（規則）                      | router        | 未実装（`tools/confidence_scorer` の値を入力にする）  | #213   |
| Orchestrator                           | 分類は中身の手法に従う                   | orchestrator  | 未確認                                      | #213   |
| Dynamic time / compute allocation      | Pure（規則）                      | orchestrator  | 未確認                                      | #213   |
| Opening / Midgame / Endgame specialist | Reference（固定）／Learning（ループ有り） | router        | `tools/opening_provider`（定跡の供給）          | #213   |
| Defensive / Aggressive specialist      | 分類は中身の手法に従う                   | policy        | 未確認                                      | #213   |
| Meta-selector（局面に応じて手法を選ぶ）             | Pure（規則）／Learning（選択を更新）      | router        | 未実装                                      | #213   |
| Ensemble voting / weighted voting      | Pure（重みが固定）／Learning（重みを更新）   | orchestrator  | 未確認                                      | #213   |

### 3.5 既存の Pure / Reference 実装の分類

既存の `tools/` 配下の実装を、本カタログの分類で見ます。分類は、コードの振る舞いから判断します。

| 既存の場所                                                     | 分類（案）                    | 理由（対局をまたぐ状態の有無）                                 |
| --------------------------------------------------------- | ------------------------ | ----------------------------------------------- |
| `tools/pure_thompson`（ThompsonSamplingEngine）             | Pure                     | 一手内の抽選が中心。対局間に統計を持ち越す場合は Learning と宣言する         |
| `tools/pure_flat_monte_carlo`                             | Pure                     | 一手内のロールアウトで統計を取る                                |
| `tools/pure_tabu_search`、`tools/pure_simulated_annealing` | Pure                     | 固定の近傍探索。対局間の更新なし                                |
| `tools/pure_cma_es`                                       | Learning（対局結果で分布を更新する場合） | 対局の結果で候補の分布を更新する。Manifest で `learning` を明示する    |
| `tools/auto_tuning`（RandomSearch / GridSearch）            | Pure（結果を見ない候補生成）         | 評価結果で次の候補を変えない。結果で変える TuningStrategy は Learning |
| `tools/risk_search`                                       | Pure                     | 固定の集約規則（最悪・CVaR）                                |
| `tools/pure_tree`                                         | Pure                     | 探索木の保存と再読込（振る舞いを変えない）                           |

## 4. I/F の定義

### 4.1 既存 I/F の扱い（変更しない）

- `engine/include/kadoka/engine.hpp` の `Engine`、`SearchLimits`、`SearchResult`、`SearchRequest`、`SearchHistoryView` は変更しません。
- Strategy は内部で動く手法の I/F です。ゲームの探索器として使うときは、`StrategyEngine` が `Engine` を継承し、Strategy の結果を `SearchResult` へ変換します。
- `Engine::search(const SearchRequest&)` を履歴つき手法が override し、`history_aware()` を `true` にします。既存の派生クラスは変更なしで動きます。
- `ParticipantRegistry` は変更しません。Strategy の識別子は、Registry の `family`、`model_version`、`search_config_hash` へ対応させます（4.6）。

### 4.2 Strategy I/F（1手の決定）

Strategy は、Game Adapter が渡す合法手の中から1手を選ぶ部品です。ゲーム固有の盤面を直接知りません。

```text
Strategy<State, Move>
  name() -> TechniqueId
      責務: 手法の識別子を返す（形式: "family.technique@version"）
  manifest() -> TechniqueManifest
      責務: Manifest v1（#209）の項目を返す。learning、trainer_ref、checkpoint_required を含む
  decide(DecisionRequest<State, Move>) -> Decision<Move>
      責務: 与えられた合法手から1手を選ぶ
      入力: 下記 DecisionRequest
      出力: 下記 Decision
  reset_game(GameContext) -> void          既定は何もしない（Learning 以外は実装不要）
      責務: 対局の開始時に、対局単位の状態を初期化する
  checkpoint_id() -> optional<string>      既定は empty（Pure / Reference）
      責務: Learning で使う checkpoint の識別子を返す。対局中は固定する
```

#### DecisionRequest（入力）

| フィールド         | 型                       | 意味                                                            |
| ------------- | ----------------------- | ------------------------------------------------------------- |
| `state`       | `const State&`          | 探索対象の局面。寿命は呼び出し側が保証する（借用）                                     |
| `legal_moves` | `std::span<const Move>` | Game Adapter が生成した合法手の列。空なら `decide` は呼ばれない（Adapter が終局扱いにする） |
| `limits`      | `SearchLimits`（既存）      | 時間・ノード・深さの制限。既存の型をそのまま使う                                      |
| `history`     | `SearchHistoryView`（既存） | 履歴の読み取り専用ビュー。履歴を使わない手法は無視してよい                                 |
| `seed`        | `std::uint64_t`         | 乱数の種。同じ入力と種で同じ結果を返す（再現性）                                      |

#### Decision（出力）

| フィールド        | 型                  | 意味                                                      |
| ------------ | ------------------ | ------------------------------------------------------- |
| `move`       | `Move`             | 選んだ手。必ず `legal_moves` の要素である。違う場合は Adapter が例外にする       |
| `score`      | `double`           | 手の評価。単位は手法ごとに異なるため、比較には使わない。仮の値（#205: 既定はセンチポーン相当の整数換算） |
| `confidence` | `optional<double>` | 確信度。範囲は [0, 1]。値がない手法は empty（#205 仮。#212 で定義する）         |
| `nodes`      | `std::uint64_t`    | 評価したノード数。推論コストの記録に使う                                    |
| `depth`      | `unsigned`         | 到達した深さ。浅い探索では 0 でよい                                     |
| `info`       | `std::string`      | 診断の文字列。UI に出すための短い説明                                    |

- 探索を途中で打ち切るときは、評価が完了した最後の合法手を返します（PURE_REFERENCE_AI_DESIGN の共通規則と同じ）。
- 投了、宣言、持将棋の提案など `EngineAction` に当たる行動は Strategy から返しません。ゲーム側の Adapter が扱います。

### 4.3 Game Adapter I/F（ゲーム固有部分）

Game Adapter は、ゲームごとに1つ作ります。Strategy と Trainer は Adapter の外のゲームを知りません。

C++ の宣言は `contract.hpp` の `GameAdapterLike`（必須）と `EvaluatingGameAdapterLike`（静的評価を持つもの）です。関数名と型は、Game AI 契約（#208）の `GameAdapter` に揃えます（4.15）。

```text
GameAdapterLike<G>（型 State、Action）
  legal_actions(State) -> vector<Action>
      責務: 合法手を列挙する（合法性の判定は Adapter の責務。パスがあるゲームはパスも Action にする）
  apply(State, Action) -> State
      責務: 手を適用した後継局面を返す。引数の局面は変更しない
  is_terminal(State) -> bool
      責務: 終局なら true を返す
  outcome(State, viewer) -> double
      責務: 終局局面の viewer 視点の値を返す。終局でだけ呼ぶ
  side_to_move(State) -> 席（0 始まり）
      責務: 手番の席を返す（Mahjong など複数人のゲームでは席を返す）
EvaluatingGameAdapterLike<G>
  evaluate(State, viewer) -> double
      責務: viewer 視点の静的評価を返す（大きいほど有利）

能力として後から足す関数（宣言は使う手法の Issue で行う）
  state_key(State) -> string     局面の同一性のキー（#210 の Transposition Table）
  features(State) -> vector      学習用の固定長の特徴量と版（#211）
  observe(State, viewer)         不完全情報の観測（#208、#212）
```

- 盤面表現、駒の種類、座標は Adapter に閉じ込めます。Shougi の Adapter は既存の `kadoka::shogi::Position` を包みます。
- `features` の版は、学習データと checkpoint に記録します。版が違う checkpoint は読み込みを拒否します。

### 4.4 Trainer I/F（学習）

Trainer は、Experience（経験の記録）から checkpoint を作ります。対局中の Strategy は checkpoint を固定して使い、更新は次の checkpoint から効きます。

```text
Trainer<Experience>
  train(TrainingBatch<Experience>, TrainingConfig) -> TrainReport
      責務: 学習用の経験から次の checkpoint を作る。対局中の Strategy には影響しない
  evaluate(HeldoutBatch<Experience>) -> Metrics
      責務: 検証用の経験で指標を出す。学習には使わない
  save_checkpoint(path) / load_checkpoint(path) -> void
      責務: checkpoint を保存・復元する。版（schema）と features の版を検査する
```

#### Experience（経験の記録）

| フィールド           | 意味                                                                   |
| --------------- | -------------------------------------------------------------------- |
| `game_id`       | 対局の識別子。train と heldout は対局単位で分ける（同じ対局を両方に入れない）                       |
| `ply`           | 手数                                                                   |
| `state_key`     | 局面キー（4.3）                                                            |
| `side`          | 手番（席）                                                                |
| `move`          | 指された手                                                                |
| `outcome`       | その対局の結果（対局が終わってから埋める）                                                |
| `source`        | `self_play`、`league`、`external` のいずれか。外部棋譜は学習材料であり、正解にしない（D-46、D-48） |
| `source_rating` | 対局の由来の rating（任意。#212 の重み付けで使う）                                      |
| `split`         | `train` か `heldout`。対局単位で決める                                         |

#### 学習の規則

- 対局中は checkpoint を固定します（PURE_REFERENCE_AI_DESIGN の規則と同じ）。
- 自己生成と外部棋譜は `source` で分け、混ぜる比率を `TrainingConfig` に書きます。
- 対局単位で train と heldout を分けます。
- 既存の `kadoka::training::Trainer`（`tools/reference_trainer`、`train_epoch`、`predict`、`save_state`、`restore_state`）は、固定データへの学習の器です。本 I/F との統合、または置き換えは #211 で決めます。この文書は既存の型を変えません。

### 4.5 Strategy と Engine の接続

```text
Engine（既存、変更なし）
  ▲
  │ 継承
StrategyEngine<State, Move>（新規。#208）
  ├─ 保持: Strategy と GameAdapter
  ├─ search(Position, SearchLimits): Adapter で合法手を作り、Strategy::decide を呼ぶ
  ├─ search(SearchRequest): 履歴を Adapter へ渡し、history_aware() を true にする
  └─ 結果: Decision を SearchResult へ変換する（action は Move）
```

- `Decision` の `score` は `score_cp` に丸めて入れます。丸めの規則は #208 で定めます（#205 仮）。
- `SearchResult::info` へは `Decision::info` を入れます。

### 4.6 Kadoka Best 共通 AI Pool への登録

| Strategy / Trainer の項目  | ParticipantRegistry の項目（既存） | 規則                                         |
| ----------------------- | --------------------------- | ------------------------------------------ |
| `technique_id` の family | `family`                    | `family.technique` の family 部分             |
| `layer`                 | `layer`                     | `raw`、`integrated`、`full` のいずれか            |
| checkpoint の識別子         | `model_id`、`model_version`  | Learning は checkpoint を model_version に入れる |
| 探索の設定                   | `search_config_hash`        | `DecisionRequest` の制限と手法の設定を正規化して hash にする |
| 時間制御                    | `time_control_config_hash`  | `SearchLimits` の既定値の設定                     |

- Pure と Reference は checkpoint を持たないため、`model_id` と `model_version` は手法の識別子で埋めます。Reference の固定モデルを差し替える場合は、手法の版（`@version`）を上げて別個体にします（#205 の決定。退けた案: Reference に任意の checkpoint を許す案は、Learning との区別が曖昧になり、C++ の登録の変更も要るためです）。
- `kind` は `classical`、`external`、`experimental` のいずれかです。Learning の個体は `experimental` を既定とします。
- 実装（#205 の完了条件 5）: `tools/kadoka_best/include/kadoka/best/technique_registration.hpp`。`TechniqueRegistration`（`technique_id`、`TechniqueClass`、`layer`、checkpoint 参照、3つの設定 hash）を `to_participant` で `Participant` に変換し、`register_technique` で `ParticipantRegistry` へ登録します。Pure・Reference は `kind=classical` で、`model_id`・`model_version` に手法の識別子（`family.technique`、版）を入れます。Learning は `kind=experimental` で、checkpoint の識別子を入れます。checkpoint の有無が分類と合わない時は `std::invalid_argument` で拒否します。試験: `kadoka_technique_registration_test`（CTest 登録済み）。
- Manifest の JSON（4.10）から登録の基本項目を作る入口は 4.12 に従い、`tools/ai_technique/manifest_registration.py` で実装しています（#205）。
- 未実装: 設定 hash の計算（探索の制限と手法の設定の正規化）。#208 の `DecisionLimits` の決定と、#209 の config_hash の取り込みに依存します（4.11）。

### 4.7 横展開 Review（#77）との接続

- 各手法の Manifest に `cross_game_review_status`（未確認、採用、不採用、保留）を持たせます（#209）。
- 移植の結果は、#214 の experiment 形式で記録します。成功と失敗の両方を残します。
- 移植先でのリーグ評価を通すまで、`採用` にしません。
- 記録の項目（#77 の記録テンプレートと対応させる項目）: 対象の手法の `technique_id`、移植元と移植先のゲーム、移植先での baseline と技法を加えた版の比較結果（rating は同じゲーム内でだけ比べる）、使った seed と config の hash、判定（未確認、採用、不採用、保留）、判定した人（主担当）と日付。
- 状態の遷移: `未確認` → `保留`（A/B の途中）または `不採用`（失敗の記録も残す）。`採用` は移植先のリーグ評価が通った後だけ。`不採用` の手法も削除せず、結果を残します。
- 状態: 上の項目と遷移は設計のみです。#77 の記録テンプレートへ書き込む処理と、移植先のリーグ評価の実行は未実装です（4.11）。

### 4.8 先行実装の内容と既存設計からの変更（#205）

実装: `tools/ai_technique/include/kadoka/ai_technique/contract.hpp`（ヘッダのみ、既存ライブラリに依存しない）。試験: `tests/kadoka_ai_technique_contract_test.cpp`（CTest 登録済み）。

| 項目 | 内容 | 状態 |
| ---- | ---- | ---- |
| `is_valid_technique_id` | `family.technique@version` の形式検査 | 実装・試験済み |
| `DecisionLimits` / `DecisionRequest` / `Decision` | 4.2 の入出力。`limits` は既存 `SearchLimits` ではなく同じ形の `DecisionLimits` を使う | 実装・試験済み |
| `StrategyLike` / `checked_decide` | 4.2 の契約。合法手外の手、範囲外の確信度、空の合法手、名前の形式違反を例外にする | 実装・試験済み |
| `Experience` / `Split` / `ExperienceSource` | 4.4 の経験の記録 | 実装・試験済み |
| `TrainingConfig` / `validate_training_config` | 由来ごとの比率が [0, 1]、合計 1 | 実装・試験済み |
| `validate_splits` | 同じ対局が train と heldout に両方入ると拒否 | 実装・試験済み |
| `TrainerLike` / `checked_train` / `checked_evaluate` | 4.4 の契約。train に heldout、heldout に train が混ざると拒否 | 実装・試験済み |

既存設計からの変更は次のとおりです（理由つき）。

- `limits` の型: 既存 `SearchLimits` は `kadoka::shogi` 名前空間で、盤面ヘッダ（`position.hpp`）に依存します。共通ヘッダをゲーム非依存に保つため、同じ形の `DecisionLimits` を置きます。`SearchLimits` との変換は `StrategyEngine`（後続）で行います。
- `history`（`SearchHistoryView`）は入れません。履歴は `Position` を使うため、Shougi 固有の型です。履歴つき探索は `StrategyEngine` の `search(const SearchRequest&)` で扱います。
- `save_checkpoint` / `load_checkpoint` は path ではなく `std::ostream&` / `std::istream&` にします。ファイルシステムに依存せず試験できるためです。ファイルへの保存は呼び出し側が行います。
- `Strategy` は `checkpoint_id()` と `manifest()` を持ちません。Learning の checkpoint 識別子は #211、Manifest は #209 で追加します。

### 4.9 未実装（依存先）

| 項目 | 依存先 | 理由 |
| ---- | ---- | ---- |
| `StrategyEngine`（`Engine` への接続、`SearchResult` への変換） | 既存 `Engine`、`Position` を使う Game Adapter（#208 の後続） | Shougi 固有の型に依存するため、ヘッダのみの範囲に入らない |
| Game Adapter（`legal_moves`、`apply`、`outcome`、`features` など） | ゲームごとの盤面実装 | ゲーム固有のため、各ゲームの実装で作る |
| Manifest v1 の項目と検証（子 Issue の本体） | #209 | 4.10 の schema と例、検査は先行して実装済み。Kadoka Best の登録との結合は #209 で行う |
| Learning の `checkpoint_id` と既存 `Trainer` との統合 | #211（既存 `tools/reference_trainer` との判断） | 学習基盤に依存する |
| 学習による分類の判定、閾値の実測 | 学習基盤と対局評価 | 学習と対局の結果が必要。本 Issue では実測しない |
| 不確実性の算出（`confidence` の値の決め方） | #212 | 確信度の定義は #212 で行う |
| 製品向けの Othello、Mahjong、Chess、Tetris の Adapter | 各ゲームのプロジェクト、#214 | オセロは試験内の Adapter だけで、本リポジトリの製品コードには置かない |

### 4.10 Manifest v1 の定義（#209 の先行分）

- schema: `doc/ai/schemas/ai_technique_manifest_v1.schema.json`（JSON Schema 2020-12）。必須項目は `technique_id`、`applicable_games`、`information_type`、`role`、`layer`、`training_required`、`inference_cost`、`training_cost`、`hardware`、`variant`、`deterministic`、`supports_confidence`、`supports_checkpoint`、`input_adapters`、`output_contract`、`known_strengths`、`failure_modes`、`source`（`project`、`license`、`experiments`）、`kind`、`cross_game_review_status` です。未知の項目は拒否します（`additionalProperties: false`）。
- 例: `doc/ai/schemas/ai_technique_manifest_examples_v1.json`（3 件。`pure.uniform_random@1`、`search.alpha_beta@1`、`learning.td_lambda@1`）。
- 検査: `python3 -I tools/ai_technique/check_manifest.py`（標準ライブラリのみ。終了コード 0 は合格、1 は違反、2 は読み込み失敗）。違反を入れた例で 1 を返すことを確かめています。
- `kind` と `cross_game_review_status` の値は 4.6 と 4.7 に従います。`cross_game_review_status` の既定値は `未確認` です。
- `variant`（#209 で追加）: `light` は CPU だけで、対局の持ち時間の中で1手を決められる版です。`heavy` は大きな学習済みモデルや GPU を要する版です。CPU・GPU の要件は `hardware` で表し、`variant` は「同じ手法の軽い版と重い版」の区別に使います。どちらかは実測の結果で決め、この文書では閾値の数値を定めません。
- `source.license`（#209 で追加）: 出典のライセンスを SPDX 識別子で書きます。例の値 `Apache-2.0` は、リポジトリの `LICENSE` に合わせました。
- 手法と checkpoint の分離: Manifest は手法の性質だけを持ちます。具体的な checkpoint の path や hash は持たず、`supports_checkpoint` で対応の有無だけを表します。checkpoint の登録は 4.6 の Registry 側で行います。
- 互換する Game Adapter の宣言: 新しい項目は作らず、`applicable_games`（対応ゲーム）と `input_adapters`（必要な機能）の組で表します。`adapter_capabilities` のような項目を足すと `input_adapters` と意味が重なるため、退けました。
- `applicable_games` は共通の名前（shougi、othello、mahjong、chess、tetris）だけを持ちます。ゲーム固有の盤面型は含みません。
- Kadoka Best の ParticipantRegistry への登録（4.6）は、この schema を読むコードが必要です。Manifest から基本項目を作る入口は 4.12 で実装し、設定 hash を含む結合は #209 と #208 の残りで行います。

### 4.11 仕様不足（#205）

Issue #205 の完了条件のうち、次は子 Issue の実装が必要で、本 Issue では満たせません。

| 完了条件 | 不足している仕様 | 必要な依存先 |
| ---- | ---- | ---- |
| Strategy の既存 `Engine` への接続 | `SearchLimits` と `DecisionLimits` の変換規則。履歴つき探索の扱い | #208 の `StrategyEngine` |
| `confidence` の値の決め方 | 確信度の算出式と、既存の `confidence_scorer` との対応 | #212 |
| checkpoint の識別子 | 既存 `tools/reference_trainer` の `Trainer` を基底にするか | #211（カタログ 7 の 2） |
| 分類の判定（学習の有無）の実測 | 学習と対局評価の結果 | #211、#214 |
| Manifest の JSON から `TechniqueRegistration` を作る変換のうち、設定 hash の計算 | `DecisionLimits` の正規化規則（search・orchestrator・time_control の各 hash の入力）。決まるまで仮の hash は作らない（#205） | #208 |
| 設定 hash の入力（#209 の config_hash） | 配布済みの config_hash は枝 `claude/ai-issue-209-w500-1798184050`（97e6559）にあり、main には未取り込み。Manifest 側の schema も枝の版と項目が一致しない（`training_required` など）。どちらを正とするかを決めていない | #209 |
| Manifest の `layer: any` | 共通 Pool の `LayerType` は raw・integrated・full だけ。`any` は部品を表すため 4.12 で拒否する（登録する時は層を決めた別の Manifest にする） | #208、#209 |
| #77 の記録テンプレートへの書き込み（4.7） | #77 の記録テンプレートの確定と、#214 の experiment 記録形式 | #77、#214 |

子 Issue（#208 から #214）の状態は、この Issue の完了条件に含めて確認します。PR のマージだけでは完成しません。

#### 決定: Pure と Reference の区別

Manifest に項目を足さず、既存の `kind` と `training_required` から `TechniqueClass` を決めます。上から順に判定します。

| 順 | Manifest の値 | `TechniqueClass` |
| -- | ---- | ---- |
| 1 | `kind` が `experimental` | `learning`（4.12 の現行の規則のまま） |
| 2 | 1 以外で `training_required` が `true` | `reference` |
| 3 | 1 以外で `training_required` が `false` | `pure` |

- `training_required` は「動かすために学習（固定データでの一度だけの学習を含む）が要るか」と読みます。対局結果で更新されるかは、この項目では表しません。
- 理由は次のとおりです。
  - 2.2 の 3 は、固定のデータで一度だけ学習して更新しない固定モデルを Reference としています。3.2 の表も、固定モデルを持つ手法を「Reference（固定）」、学習の要らない手書きの評価を Pure としています。
  - `training_required` は必須項目で、4.10 の schema と、枝にある #209 の版の両方にあります。#209 の変換は、項目の追加なしで分類を作れます。
  - C++ の `to_participant` は Pure と Reference を同じく扱います（`kind=classical`、checkpoint なし）。区別は分類の名前だけに使うため、専用の項目は要りません。
- 例（4.10 の 3 件）: `pure.uniform_random@1` と `search.alpha_beta@1` は `pure`、`learning.td_lambda@1` は `learning` です。固定の prior を持つ PUCT は、prior が学習済みなら `reference`、手書きなら `pure` です。
- 学習の要らない手法を比較の基準に使っても、分類は `pure` です。比較の基準という役割は、分類の値にしません。

| 退けた案 | 理由 |
| ---- | ---- |
| `kind`（または新しい項目）で区別する | `kind` は由来と Registry の種別を表します（4.6、4.10）。`pure`・`reference` の値を足すと意味が混ざります。新しい項目は schema と例の変更が要り、`training_required` と矛盾する値を書けます |
| 外部の参照実装を呼ぶかで区別する | 2.1 の Reference は比較の基準の意味で、外部の呼び出しは条件ではありません。外部由来は `kind=external` で表せます。実行時の依存は Manifest にありません |
| 区別しない（常に `pure`） | 登録の結果は同じですが、2.1 の 3 区分と `TechniqueClass::reference` が使われなくなります |

- 反映の残り: `tools/ai_technique/manifest_registration.py` は `is_learning` だけを返します。上の表の実装は #209 の変換で行います。
- 見直す条件: 学習済みでない固定モデルを Reference にする必要が出た時は、項目の追加を #209 で検討します。

### 4.12 Manifest から共通 Pool へ登録する入口（#205）

- 入口: `tools/ai_technique/manifest_registration.py`。Manifest（JSON の dict）を受け、技法の種類に依らず次の処理をします。
  1. `manifest_errors` で schema（4.10）に照らして検査する（違反は `ValueError`）。
  2. `layer` が `any` の Manifest は拒否する（共通 Pool の層は raw・integrated・full）。
  3. `kind` が `experimental` のものを学習の個体とし、`supports_checkpoint` が `true` であることを確かめる。
  4. `to_registration_base` は `technique_id`、`layer`、`is_learning`、`supports_checkpoint` を返す。
- 戻り値の `is_learning` と `TechniqueRegistration` の対応: `true` は `TechniqueClass::learning`、`false` は `pure` または `reference`。どちらにするかは 4.11 の「決定: Pure と Reference の区別」に従い、`training_required` で決めます。この入口は `training_required` をまだ返しません。
- 設定 hash（`search_config_hash`、`orchestrator_config_hash`、`time_control_config_hash`）は、この入口では作りません。#208 の `DecisionLimits` の規則が決まってから、4.6 の規則で呼び出し側が作ります。
- 試験: `tests/ai_technique_manifest_registration_test.py`（CTest の `kadoka_ai_technique_manifest_registration_test` に登録）。例の 3 件が通ること、`any`・checkpoint の欠落・未知の項目・形式違反を拒否することを確かめます。

### 4.13 5 ゲームでの表現可能性レビュー（#208）

Shougi、Othello、Mahjong、Chess、Tetris を、4.1 から 4.5 の契約で表せるかを確かめました。判定の根拠は、`tools/ai_technique/include/kadoka/ai_technique/contract.hpp` の宣言です。

| ゲーム | 情報・確率 | 契約での表し方 | 判定 |
| ---- | ---- | ---- | ---- |
| Shougi | 完全情報、確率なし、交互着手 | `State` は Adapter の局面型。`legal_moves` は合法手の列、`Move` は手の型。終局は Adapter の `outcome` で判定 | 表現できる |
| Chess | 完全情報、確率なし、交互着手 | Shougi と同じ。手番が無い局面（ステイルメイト）は Adapter が終局として扱う | 表現できる |
| Othello | 完全情報、確率なし、交互着手 | Shougi と同じ。パス（合法手が空）は `DecisionRequest` の規則（空の合法手では `decide` を呼ばない）に従い、Adapter が手番を進める | 表現できる（パスは Adapter の規則） |
| Mahjong | 不完全情報、確率あり | 観測（hidden）は `State` を Adapter が観測から作る形で表せる。確率イベント（chance node）は契約に型がなく、Expectimax（#210）で拡張点として追加する | 部分的。chance node は未表現（#210） |
| Tetris | 単独プレイ、確率あり（ピースの順）、連続的な得点 | 確率イベントは Mahjong と同じ拡張点。得点は `Experience::outcome` の [0, 1] へ Adapter が写す。時間の制限は `DecisionLimits` で表す | 部分的。得点の写像と確率イベントは未表現（#210、#212） |

判定の要点は次のとおりです。

- 合法手の生成、局面の更新、終局の判定は Game Adapter の仕事です。共通の契約は Adapter の関数の形だけを約束し、盤面の型は持ちません。
- Mahjong と Tetris の拡張点（chance node、観測の型）は、この契約では宣言していません。宣言の追加は #210 と #212 で行います。今の契約を変える必要があるかは、その時点で判断します。
- 軽量な Strategy を 2 種類差し替える試験（`test_coin_row_two_games` などの toy の局面）は、契約の形を確かめるものです。将棋とオセロの Adapter を使う試験は 4.14 に書きます。

### 4.14 軽量な代表手法の複数ゲームでの実行（#205）

実装: `tools/ai_technique/include/kadoka/ai_technique/baselines.hpp`。試験: `tests/kadoka_ai_technique_games_test.cpp`（CTest の `kadoka_ai_technique_games_test`）。

| 識別子 | 内容 | 将棋 | オセロ |
| ---- | ---- | ---- | ---- |
| `pure.uniform_random@1` | seed から一様に1手を選ぶ | 動作確認 | 終局まで動作確認 |
| `search.greedy@1` | 1手読み（静的評価が最大の手） | 駒を取る手を選ぶことを確認 | 終局まで動作確認 |
| `search.minimax@1` | 固定深さ（既定 2）のミニマックス | 初期局面から 12 手 | 終局まで動作確認 |

- 手法は `GameAdapterLike` だけを通して局面を扱い、同じコードを2ゲームで使います。
- 将棋の Adapter は既存の core（合法手、局面の更新）を使います。履歴を持たないため、千日手などの裁定は扱いません。
- 二人零和ゲームが前提です。得点を競う Tetris や4人の Mahjong には、そのまま使いません。
- 強さの評価はしていません。契約で動くことの確認だけです。

| 案 | 判定 | 理由 |
| ---- | ---- | ---- |
| Adapter を試験内に置き、将棋とオセロで動かす | 採用 | 「複数ゲーム」を実際の規則で確かめられ、本リポジトリに他ゲームの製品コードを増やしません |
| Nim などの toy の局面だけで済ませる | 退けた | Issue が挙げるゲームではなく、境界の確認が弱くなります |
| オセロの盤面を `tools/` の製品コードにする | 退けた | 「盤面や合法手生成は共通化しない」方針と範囲を超えます |

### 4.15 Game AI 契約（#208）と Technique Manifest（#209）との対応

`doc/ai/GAME_AI_CONTRACT_V1.md`（PR #897）と `doc/ai/AI_TECHNIQUE_MANIFEST_V1.md`（PR #898）は、本書の更新時点で main に未取り込みです。内容を読み、次のとおり対応させます。

| 項目 | 本書（`contract.hpp`） | #208 の枝 | 扱い |
| ---- | ---- | ---- | ---- |
| Adapter | `legal_actions`、`apply`、`is_terminal`、`outcome`、`side_to_move` | 左の先頭4つと `observe` | 名前と型を揃えた。`side_to_move` を持つ #208 の Adapter は `GameAdapterLike` を満たす |
| Strategy | `decide`（1手） | `rank`（全合法手の順位表） | `rank` の先頭を返す薄い包みで `decide` にできる。順位表が要る手法は `rank` を使う |
| 制限 | `DecisionLimits`（時間、ノード、深さ） | `ComputeBudget`（時間、ノード、中断） | 時間とノードは同じ意味。深さと中断要求の統合は #208 |
| seed | `DecisionRequest` ごと | Strategy の構築時 | どちらも同じ入力で同じ結果。包みは構築時の seed を使う |
| Trainer | `train`、`evaluate`、`save_checkpoint`、`load_checkpoint` | `train`、`resume` | `resume` は `load_checkpoint` の後の `train` で作れる |

| 項目 | 本書の schema（4.10） | #209 の枝の schema | 扱い |
| ---- | ---- | ---- | ---- |
| 対象ゲーム | shougi、othello、mahjong、chess、tetris | othello、shogi、tetris | #205 は5ゲームが対象なので本書の語彙を保つ。#209 の取り込み時に5ゲームと `shougi` の綴りへ合わせる必要がある |
| 項目名 | `deterministic`、`supports_confidence`、`supports_checkpoint`、`input_adapters` など | `stochasticity`、`confidence_support`、`checkpoint_support`、`compatible_adapter_capabilities` など | 検査の正本は #209 が取り込まれた時点で1つにする。それまで 4.12 の入口は 4.10 の schema を使う |

- 退けた案: #209 の枝の schema へ今すぐ合わせる案です。mahjong と chess を表せず #205 の目的に反し、main に無い形式へ依存するためです。

## 5. 仮の値（#205 で定めた値）

仮の値は、この文書の同じ行に Issue 番号（#205）を書きます。

| 項目                | 仮の値                          | 理由                             | 確定先  |
| ----------------- | ---------------------------- | ------------------------------ | ---- |
| `score` の単位       | センチポーン相当の整数換算（#205）          | 既存の `score_cp` と揃える            | #208 |
| `confidence` の範囲  | [0, 1]（#205）                 | #212 の確信度と揃える                  | #212 |
| `seed` の型         | `std::uint64_t`（#205）        | 既存の `nodes` と同じ整数型             | #208 |
| ミニマックスの既定の深さ | 2（#205） | 軽量な代表手法として試験が短時間で終わる値 | #210 |
| 終局値の倍率 | 1e9（#205） | 静的評価より勝敗を常に優先する | #210 |
| 学習の判定の境界（持ち越しの定義） | 対局をまたいで保存されるものを持ち越しとする（#205） | Issue の「対局結果や経験で振る舞いが変わる」に合わせる | #211 |
| `Experience::outcome` の範囲 | 手番側から見た期待値、[0, 1]（#205） | 勝率の期待値として扱い、引き分けは 0.5 とする | #211 |
| 比率の合計の許容誤差 | 1e-9（#205） | 浮動小数の丸めだけを許す | #211 |
| `DecisionLimits` の型 | `SearchLimits` と同じ形の独立した型（#205） | 共通ヘッダをゲーム非依存に保つため（4.8） | #208 |

## 6. 子 Issue への割り当て

| 子 Issue | この文書で定めた範囲                             | 残り                                    |
| ------- | -------------------------------------- | ------------------------------------- |
| #208    | 4.1 から 4.5 の I/F。C++ の宣言と試験            | 宣言、`StrategyEngine`、Adapter の実装       |
| #209    | 4.6 の項目と 2.2 の `learning` 判定、4.10 の schema と検査 | Kadoka Best ParticipantRegistry への登録       |
| #210    | 3.1 の分類と既存の場所                          | 未確認の手法の既存実装確認、未実装の手法（Beam、Expectimax） |
| #211    | 3.2 の分類、4.4 の Trainer                  | 学習の実装、既存 Trainer との統合の判断              |
| #212    | 3.3 の分類、`confidence` と `source_rating` | 不確実性の算出、Active Learning の実装           |
| #213    | 3.4 の分類                                | Router と Orchestrator の実装             |
| #214    | 4.7 の記録形式                              | 横断ベンチマークの実施                           |

## 7. 判断した事項（#205）

| 事項 | 決定 | 退けた案と理由 |
| ---- | ---- | ---- |
| 分類の名称 | 対局結果で更新するかで `Reference` と `Learning` を分ける。`PURE_REFERENCE_AI_DESIGN.md` の「学習型」（回帰木、SVM など）は、固定データで学習して更新しないため `Reference` に当たる | 学習の有無で分ける案は、固定モデルと学習ループを区別できない |
| 既存の `Trainer` | `TrainerLike` を別の concept にし、`tools/reference_trainer` は変えない。実装の接続は #211 | 既存の `Trainer` を基底にする案は、経験の分割の検査を持たず、ゲーム非依存でもない |
| Strategy の型の形式 | テンプレートと concept。実行時に並べる必要が出た時は #208 で型消去の包みを足す | 型消去（`std::any` の手）は、手ごとのコピーと型検査の喪失がある |
| 設定で分類が変わる手法 | prior や重みを対局結果で更新する構成は、`kind: experimental` の別の Manifest にする | 新しい `learning` の項目は `training_required` と矛盾する値を書ける |

## 8. 検証

- 先行実装（4.8、4.14）の試験: `kadoka_ai_technique_contract_test` と `kadoka_ai_technique_games_test` を CTest で実行します（Release、`-j1`、1コア指定でビルド）。
- Manifest の検査（4.10）: `python3 -I tools/ai_technique/check_manifest.py`。
- Manifest から登録の基本項目を作る入口（4.12）: `taskset -c 0 nice -n 19 python3 -I tests/ai_technique_manifest_registration_test.py`。
- 文書の検査: `python3 tools/check_docs.py doc`、`python3 tools/check_links.py doc/README.md`。
- 手抜きの検査: `python3 tools/check_shortcuts.py --base origin/main --head HEAD`。
- 検査の結果は、この作業の完了報告に記録します。

## 関連文書

- [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)
- [Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md)
- [Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)
- [Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md)
- [αβ探索 v1](tree/ALPHA_BETA_SEARCH_V1.md)
- [名前なし手法単体AI（Reference AI）の個別設計](../development/PURE_REFERENCE_AI_DESIGN.md)
