# Random Family v1

## 要約

- 目的: 乱数を入れる場所を分けた探索AI群（R0〜R12）を作り、強さ（後悔の小ささ）と多様性（確率分布のエントロピー）の組で比較できるようにします。
- 状態: 実装済み（部分）。R0〜R12、設定の保存形式、取消、記録、指標、被覆比較、画面向け JSON、Registry 登録を実装しました。対局ハーネス、#351 の MINOR の棋譜、#323 の画面への接続は未接続です（後述の「未接続の依存」）。
- 最終確認日: 2026-12-28
- 親ページ: [設計書の目次](../README.md)
- 関連機能・ADR: [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[移動選択 v1](../training/MOVE_SELECTOR_V1.md)、Issue #352（親 #205、関連 #207 #317 #323 #351 #350 #16 #473 #428 #217）

## 背景と範囲

- 解決する問題: 単一の「ランダムAI」では、生成される探索分布や棋譜の多様性を制御できません。乱数を入れる場所ごとに方式を分け、同じ条件で比べられるようにします。
- 対象: 方式の選択（R0〜R12）、設定の検査、seed による再現、選択の記録（provenance）、RandomnessBudget、DatasetValue の式、強さと多様性の指標と Pareto 前線、被覆比較、画面向け JSON、AI creation tool 向けの部品、Registry 登録。
- 対象外: 対局の組み合わせ（PairingValue）、family cap の運用、#323 の画面の描画、#351 の MINOR の実装。

## 乱数を入れる場所（11分類）

| 分類                            | 対応する方式                       |
| ----------------------------- | ---------------------------- |
| LegalMove（合法手の選択）             | R0 Uniform、R4 Epsilon-Greedy |
| FilteredCandidate（除外後の候補）     | R1 RandomAvoid、R3 Top-K      |
| ScoreToProbability（評価値から確率）   | R2 Softmax                   |
| CandidateRank（候補の順位）          | R5 Rank Random               |
| UncertaintyResponse（不確かさへの反応） | R6 Confidence Random         |
| GamePhase（局面の段階）              | R7 Phase Random              |
| SearchCompute（探索量）            | R8 Search-Budget Random      |
| EvaluatorWeights（評価項目の重み）     | R9 Evaluator Mix             |
| Objective（人格・目的）              | R10 Persona                  |
| Opening（序盤）                   | R11 Opening Random           |
| BranchPoint（分岐点）              | R12 Branch Random            |

方式の機械名は `pure_uniform_random_v1` などの Pure 名です（一覧は実装の `family_name`）。R1 は既存 #207 の悪手回避を、Random Family の正式な方式として位置づけます。

## 設定（config schema）

`RandomFamilyConfig` が方式と全パラメータを持ちます。主な項目は次のとおりです。

- 共通: `family`、`global_seed`、`participant_id`、`game_id`、`child_depth`（1〜64、既定2）、`node_limit`。
- 方式ごと: `avoid_preset`（loose / standard / strict）、`softmax_temperature`（T。0は最善の手の一様抽選）、`top_k`・`adaptive_top_k`・`adaptive_margin`、`epsilon`、`rank_lambda`、`confidence_scale`・`confidence_max_epsilon`、`phase_epsilon`（序盤・中盤・終盤）、`opening_plies_end`・`endgame_start_ply`、`budget_min_depth`・`budget_max_depth`、`evaluator_alpha`（Dirichlet の6成分）、`opening_min_plies`・`opening_max_plies`、`branch_plies`。

値の範囲は `validate_config` が検査し、範囲外は `invalid_argument` にします。

追加の項目は `schedule`（fixed / phase / confidence / decay）、`decay_half_games`、`completed_games`、`confidence_disagreement_specs`・`confidence_disagreement_weight`、`evaluator_sample_per_game`、`rare_move_bonus`、`opening_temperature` です。

`config_to_map` と `config_from_map` が保存形式です。AI creation tool はこの名前と値で部品（RandomSelector・RandomSchedule・RandomizedCompute・RandomizedEvaluator・RandomizedPersona）を組み合わせます。未知の名前と解釈できない値は拒否します。対局ごとの値（`participant_id`・`game_id`・`completed_games`）は含めません。

## 抽選の仕組み

1. 合法手を生成し、方式に応じて候補ごとの確率分布 P(a|s) を作ります。
1. 分布は必ず全合法手の長さで、和は1です。
1. seed から作った乱数で1回だけ抽選します。

評価は `alpha_beta` の探索で、着手後の局面を `child_depth` 探索した値の符号を反転して求めます（`not_minus` と同じ規則）。相手に合法手が無い時は詰みとして確定します。指定の深さまで完了しなかった候補は確定しない扱いとし、確率分布の候補から外します。確定した候補が1つも無い時は一様分布にし、`fallback` を true にします。

方式が評価しない場合（R0 や序盤のランダム区間）も、記録（regret・候補の評価）のために既定の評価を求めます。この評価は抽選には使いません。

## 方式ごとの分布

- R0 Uniform: 全合法手に 1/n。
- R1 RandomAvoid: 評価 ≥ -基準 の候補に一様。候補が無ければ最善の手。
- R2 Softmax: P(a) ∝ exp((s(a) − max) / T)。T=0 は最善（同点は均等）。
- R3 Top-K: 評価の高い順の先頭 K 手に一様。`adaptive_top_k` では最善との差が `adaptive_margin` 以内の数（最低1）。
- R4 Epsilon-Greedy: P = ε/n + (1−ε)·最善の一様分布。ε は `schedule` で、固定値、段階別（`phase_epsilon`）、差から計算（R6 の gap の式）、対局数で減衰（ε / (1 + 対局数 / `decay_half_games`)、仮の半減数 1000、#352）から選びます。
- R5 Rank Random: 順位 r に exp(−λr) を正規化して割り当てる（評価の絶対差は使わない）。
- R6 Confidence Random: ε = max_ε × u。u は scale / (scale + gap)。gap は最善と次善の差（候補が1つ以下なら0）。`confidence_disagreement_specs` を指定した時は、各評価器の最善手から不一致度 d を求め、u = (1−w)·u + w·d にします（w の仮の既定値 0.5、#352）。指定が空なら gap だけを使います（評価器の数だけ探索量が増えるため、既定は空です）。
- R7 Phase Random: 段階（序盤・中盤・終盤）ごとの ε で、R4 と同じ混合。`phase_epsilon_preset` が、順方向、逆順、1段階だけの preset を返します（値は仮、#352）。
- R8 Search-Budget Random: 深さを [min, max] から一様に決め、その深さの評価で最善を選ぶ。探索量は深さだけを乱数化します。実時間は seed で再現できず、ノード数の打ち切りは候補ごとの深さが揃わないため退けました。
- R9 Evaluator Mix: 評価項目6種の重みを Dirichlet(α) からサンプルし、整数の重みの spec を作って最善を選ぶ。`evaluator_sample_per_game` を true にすると、対局ごとに1回だけサンプルします。
- R10 Persona: 対局開始時（手数0）に9種の人格から1つ選ぶ。対局中は同じ人格を使う。rare_move は、呼び出し側が手の出現数を渡すと `round(希少度 × rare_move_bonus)` を抽選用の評価に足します（記録の評価と regret は変えません。仮の加点 100、#352）。出現数が無い時は素材評価だけです。
- R11 Opening Random: 対局開始時に序盤の手数 N を [min, max] から決める。手数が N 未満は一様（`opening_temperature` を指定した時は Softmax の重み付き）、以後は最善。
- R12 Branch Random: `branch_plies` の手数だけ上位K手に一様。それ以外は最善。
- 分岐点の判定（`detect_branch_plies`）: 定跡の各手数で定跡手が2つ以上ある手数を昇順に返す。負の手数は `invalid_argument`。

## 停止理由と取消

`select` の第3引数 `SelectionControl` に停止要求を渡せます。候補の評価の前ごとに確認し、要求があれば手も確率も返さず、`stop_reason` を `cancelled` にします。代わりの手を返す案は、取消した手が学習データに混ざるため退けました。1候補の探索の途中では止まりません。合法手が無い局面は `no_legal_moves`、通常は `completed` です。

先後を反転した局面では、手番側の視点の評価と確率の集合が一致することを期待値にします（候補の生成順は反転で変わるため、順序は比べません）。

## seed と再現

`derive_seed(global_seed, participant_id, game_id, ply, component_id)` が決定ごとの seed を作ります。段ごとに splitmix64 で混ぜるため、参加者と対局を入れ替えた組も別の seed になります。構成要素の番号（手の抽選・探索量・人格・序盤）で乱数を分けます。

乱数は mt19937_64 を使います。記録の `rng_version` は `splitmix64-seed+mt19937_64/v1` です。同じ設定・局面・手数なら、記録の JSON が完全に一致します。正規分布は Box-Muller で作るため、対数と余弦の実装（libm）に依存します。同じ実装の環境で再現する前提です。

## 記録（provenance）

`DecisionTrace` と `trace_to_json` が次を残します。

- seed、rng 版、方式の機械名、主な乱数の場所、手数と段階。
- サンプルした値（Dirichlet の重み、探索の深さ、人格の番号、N、ε、gap、一様抽選の値など）。
- 候補集合（生成順）、候補ごとの評価と確定の有無、確率分布、選んだ手。
- `source_family` は常に `random_exploration` です。

記録は random 手を正解扱いせず、選んだ手・候補・確率・評価・結果を分けて保存します。`capped_sample_count` は family cap を計算するだけで、元の件数を変えません（Raw match store は削除しません）。

## RandomnessBudget と DatasetValue

- `RandomnessBudget`（`accumulate_budget`）は、決定数・確率が正の手が2つ以上あった決定数・エントロピーの合計・後悔の合計・`−log P(最善手)` の合計（KL(one-hot 最善 ‖ 選択分布) に等しい。確率0なら無限大）を集計します。
- `dataset_value` は CoverageGain + Novelty + RelabelUtility + Diversity − CorruptionCost を返します。
- `measure_dataset_coverage` は、呼び出し側が作る鍵（局面の鍵・手の鍵）から一意な局面数・一意な辺数（局面と手の組）・基準集合に無い新しい辺数を数えます。Core に依存しない部品です。
- 各項目は 0 以上 1 以下の割合を返す純粋関数です（`coverage_gain_score`・`novelty_score`・`relabel_utility_score`・`diversity_score`・`corruption_cost_score`。共通部分は `unit_ratio`）。重みは `DatasetValueWeights` で、既定値は仮の 1.0（#352）です。`weighted_dataset_value` が重み付きの和を返します。定義と既定値は次の節を正とします。

## 学習記録・被覆比較・画面向け JSON

`random_family_analysis.hpp` が次を提供します。

- `TrajectoryRecord`: 打った手の記録、後からの強い再解析、対局結果を別の項目にします。`count_relabel_changes` は `relabel_utility_score` の入力を数えます。
- `compare_exploration`: 方式ごとの対局の辺から、1000対局あたりの新しい辺、有用な稀な辺と golden の発見数、重複率、100万ノードあたりの新しい辺を求めます。#351 の MINOR は同じ `ExplorationRun` を渡して比べます。
- `dashboard_json`: seed、確率分布、選んだ順位、regret、サンプル値、予算、段階ごとのエントロピー、rating、CoverageGain、DatasetValue を #323 の画面へ渡す形にします。

## 指標と Pareto 前線

`benchmark_families` は同じ局面列に各方式を適用し、次を集計します。

- 平均の後悔（強さの損失。小さいほど強い）。
- 平均のエントロピー（決定ごとの確率分布。大きいほど多様）。
- 異なる選択手の割合（決定数に対する比）。
- CoverageGain（`reference` の辺に無い辺の割合）。
- rating は空です。対局評価（#351）の値を呼び出し側が入れます。

`mark_pareto_frontier` は、後悔の小ささと多様性の大きさの両方で他に支配されない方式に `pareto_optimal` を付けます。局面の手数は、列の添字とします。Pareto の軸は後悔とエントロピーの2つです。rating は未計測があり、CoverageGain は基準の集合に依存するため、軸にしませんでした。

## 純粋部品の既定値と退けた案

Issue #352 で仕様が未定の項目は、次の仮の定義で純粋関数にしています。値はすべて 0 以上 1 以下です。実測後に決めます（#352）。

| 部品 | 既定の定義（仮、#352） | 退けた案 |
| --- | --- | --- |
| `coverage_gain_score` | 基準に無い新しい辺数 ÷ 一意な辺数 | 対数で飽和させる案（件数の多い学習で差が潰れるため退けた） |
| `novelty_score` | 基準に無い新しい局面数 ÷ 一意な局面数 | 辺の新規率と足す案（同じ新しさを二重に数えるため退けた） |
| `relabel_utility_score` | 再評価で最善手が変わった局面数 ÷ 再評価した局面数 | 評価値の差の総和（評価値の単位と上限が未定のため退けた） |
| `diversity_score` | 異なる手の数 ÷ 件数 | エントロピー（決定ごとの分布を持たず、件数が少ないと不安定なため退けた） |
| `corruption_cost_score` | 不正と判定された件数 ÷ 件数 | 件数に比例させる案（学習データの規模に依存するため退けた） |
| `DatasetValueWeights` | 全項目 1.0（#352） | 項目ごとに 0.5 などを置く案（根拠となる実測が無いため退けた） |
| `disagreement_score`（R6） | (評価器数 − 最善手の最多件数) ÷ 評価器数。0 または 1 個なら 0 | 最善手の分布のエントロピー（評価器数が少ないと段階が粗く、log の底も決める必要があるため退けた）。全員一致か否かの2値（段階が無いため退けた） |
| `move_rarity_scores`（R10） | 1 − 出現数 ÷ 総出現数。総出現数が 0 なら全て 0 | 1 ÷ 出現数（上限が無く正規化が必要なため退けた）。−log(出現割合)（上限が無いため退けた） |

`disagreement_score` は R6、`move_rarity_scores` は R10 の rare_move が使います。

## 未接続の依存

完了条件のうち、次の接続部分だけが未接続です。

- RandomAvoid（#207）: 本方式の R1 が正式な member です。#207 の悪手判定の差し替えは、#207 の実装が main に入った後に接続します。
- 対局と rating（#351 の対局評価）: `FamilyBenchmarkRow::rating` と `TrajectoryRecord::result` が口です。
- MINOR（#351）: `ExplorationRun` が口です。MINOR の棋譜が無いため、実測の比較はしていません。
- 画面（#323）: `dashboard_json` と `component_catalog_json` が口です。画面の描画と GUI の部品の組み合わせは未実装です。
- 定跡の読み込み: `detect_branch_plies` の結果を `branch_plies` に渡します。手の出現数は `SelectionControl::move_count` が口です。
- 実棋譜の Strength × Diversity の実測は、対局の実行と局面の選定が必要です（未決、#352）。

初期値（悪手の閾値・人格の重み・整数化の倍率 100）は、Issue #352 の番号つきで実装に書いています。実測後に決めます。

## 仮の扱い（#352）

- 千日手・入玉宣言・持将棋: 選択器は履歴を受け取らないため判定しません。対局ハーネス側の終局判定に任せます。
- 同点: Softmax（T=0）と最善の選択は均等に扱い、Top-K と Rank は生成順（添字の小さい順）で順位を付けます。
- DatasetValue の正規化と重み、disagreement、希少度は「純粋部品の既定値と退けた案」の仮の定義です。

## Registry 登録

`make_random_family_participant` と `register_random_family_participant`（`tools/random_family/include/kadoka/random_family/random_family_registry.hpp`）が、R0〜R12 の各方式を [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md) の個体にします。

- 個体の種別は classical、層は raw、family と model_id は方式の機械名（`pure_*_v1`）、model_version は `v1` です。
- `search_config_hash` は global_seed を含む全パラメータから作ります。`participant_id` と `game_id` は対局ごとの値なので個体IDに含めません。
- 設定は選択器で検証し、範囲外は `invalid_argument` にします。同じIDの二重登録も拒否します。
- 対局への接続は #351（MINOR との比較）、画面は #323 の後続です。

## 検証

- 単体テスト: `kadoka_random_family_test`（`tests/random_family_test.cpp`）が、一様・seed 再現・Softmax・Top-K・Rank・Epsilon・RandomAvoid・段階・探索量・重み・人格・序盤・分岐・記録・予算・DatasetValue の部品（一意な局面・辺）・指標・不正入力・詰みの局面（合法手なし）の空の記録・取消・先後反転・schedule・不一致・対局ごとの重み・希少手・重み付き序盤・設定の往復・学習記録・被覆比較・画面向け JSON を検証します。
- Registry 登録: `kadoka_random_family_registry_test`（`tests/random_family_registry_test.cpp`）が、13方式のIDの一意性と再現性、対局ごとの識別子が ID に入らないこと、二重登録と範囲外の拒否、保存形式の往復を検証します。
- 実行: `cmake -S . -B <build> -DBUILD_TESTING=ON` の後、`ctest -R random_family`。

## 関連資料

- 実装: `tools/random_family/include/kadoka/random_family/random_family.hpp`、`tools/random_family/src/random_family.cpp`。Registry 登録: `tools/random_family/include/kadoka/random_family/random_family_registry.hpp`、`tools/random_family/src/random_family_registry.cpp`。
- 評価の基盤: `tools/alpha_beta/`（`AlphaBetaSearch`、`make_evaluator_from_spec`）。
- 比較の基準: [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[移動選択 v1](../training/MOVE_SELECTOR_V1.md)。
