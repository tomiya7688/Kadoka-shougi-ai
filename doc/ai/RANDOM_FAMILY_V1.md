# Random Family v1

## 要約

- 目的: 乱数を入れる場所を分けた探索AI群（R0〜R12）を作り、強さ（後悔の小ささ）と多様性（確率分布のエントロピー）の組で比較できるようにします。
- 状態: 実装済み（部分）。方式と記録・指標の核、R0〜R12 の Registry 登録、乱数の場所（根・葉・着手選択）の分離指定、乱数源の注入、基準評価による Strength × Diversity は実装しました。GUI、MINOR との比較、定跡の読み込みは未実装です（後述の「未達」）。定跡の手数ごとの手の数から分岐点を求める部品は実装しました。
- 最終確認日: 2026-12-28
- 親ページ: [設計書の目次](../README.md)
- 関連機能・ADR: [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[移動選択 v1](../training/MOVE_SELECTOR_V1.md)、Issue #352（親 #205、関連 #207 #317 #323 #351 #350 #16 #473 #428 #217）

## 背景と範囲

- 解決する問題: 単一の「ランダムAI」では、生成される探索分布や棋譜の多様性を制御できません。乱数を入れる場所ごとに方式を分け、同じ条件で比べられるようにします。
- 対象: 方式の選択（R0〜R12）、設定の検査、seed による再現、選択の記録（provenance）、RandomnessBudget、DatasetValue の式、強さと多様性の指標と Pareto 前線、AI creation tool 向けの対応表。
- 対象外: 対局の組み合わせ（PairingValue）、family cap の運用、#323 の画面、#351 の MINOR との比較。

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

## 乱数の場所の分離指定

`RandomFamilyConfig.sites`（`RandomSites`）で、方式とは独立に3か所を指定します。同じ seed で1か所だけを変える対照実験ができます。

| 場所 | 指定 | 動き | 既定（乱数の追加なし） |
| --- | --- | --- | --- |
| 根 | `root.sample_size` | 合法手を非復元抽選し、対象の手だけを評価して選びます。対象外の確率は0です。0 または合法手数以上なら全手です。 | 0 |
| 葉 | `leaf.noise_amplitude` | 評価値に -幅〜+幅 の雑音を足します。雑音は決定の seed と局面（手数を除く SFEN）で固定です。詰み点には足しません。 | 0 |
| 着手選択 | `selection.enabled` | false なら方式の分布を使わず、最大評価の手（同点は生成順の先）を選びます。 | true |

- 記録は、全合法手の `candidates` と根の対象 `root_included`、`root_sample_size`、`leaf_noise_amplitude` を残します。
- 記録の `regret` と `best_score` は、根の対象内かつ雑音込みの値です。強さの比較には次の基準評価を使います。
- 葉の雑音の幅の上限 100000 は初期値です（#352）。
- 3つの指定は Registry の `search_config_hash` に含めます。

採用した案と退けた案は次のとおりです。

- 採用: 方式（Family）と直交する設定にします。退けた案は、根・葉の乱数を新しい Family にする案です（方式との組み合わせを作れず、効果を分けて測れないためです）。
- 採用: 葉の雑音は局面の関数にします。退けた案は、評価のたびに乱数列を進める案です（探索順や枝刈りで値が変わり、再現と同一局面の一貫性が崩れるためです）。
- 採用: 根は指定した手数の非復元抽選にします。退けた案は、手ごとに確率で残す案です（対象が0手になる場合の扱いが要るためです）。

## 乱数源の注入

`RandomFamilySelector` は `RandomSourceProvider`（版名と、seed から `RandomSource` を作る関数）を受け取ります。根・葉・着手選択・探索量・人格・序盤の抽選がこの乱数源を使います。省略時は mt19937_64 です。seed は注入に関係なく `derive_seed` で作ります。版名は記録の `rng_version` に書くため、空と、引用符・逆斜線・制御文字を含む名前は拒否します。同じ seed には同じ列を返すことが再現の条件です。`benchmark_families` と Registry 登録は既定の乱数源を使います。

退けた案は、`std::function<double()>` を1本だけ渡す案です。呼び出し順に結果が依存し、決定と構成要素ごとの再現ができないためです。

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
- R4 Epsilon-Greedy: P = ε/n + (1−ε)·最善の一様分布。
- R5 Rank Random: 順位 r に exp(−λr) を正規化して割り当てる（評価の絶対差は使わない）。
- R6 Confidence Random: ε = max_ε × scale / (scale + gap)。gap は最善と次善の差（候補が1つ以下なら0）。
- R7 Phase Random: 段階（序盤・中盤・終盤）ごとの ε で、R4 と同じ混合。
- R8 Search-Budget Random: 深さを [min, max] から一様に決め、その深さの評価で最善を選ぶ。
- R9 Evaluator Mix: 評価項目6種の重みを Dirichlet(α) からサンプルし、整数の重みの spec を作って最善を選ぶ。
- R10 Persona: 対局開始時（手数0）に9種の人格から1つ選ぶ。対局中は同じ人格を使う。
- R11 Opening Random: 対局開始時に序盤の手数 N を [min, max] から決める。手数が N 未満は一様、以後は最善。
- R12 Branch Random: `branch_plies` の手数だけ上位K手に一様。それ以外は最善。
- 分岐点の判定（`detect_branch_plies`）: 定跡の各手数で定跡手が2つ以上ある手数を昇順に返す。負の手数は `invalid_argument`。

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

## 指標と Pareto 前線（Strength × Diversity）

`benchmark_families` は同じ局面列に各方式を適用し、次を集計します。

- 強さの損失 `mean_regret`: 全方式で共通の基準評価 `StrengthReference`（乱数なし）に対する期待後悔 Σ P(a) × (最大 − s(a)) の局面平均です。小さいほど強いです。評価値は ±`score_clip`（初期値 3000、#352）に丸めます。確率が正の手の基準評価が未確定の局面は除き、残った数を `strength_decisions` にします。
- 多様性 `move_entropy`: 決定ごとの確率分布のエントロピーの平均です。大きいほど多様です。
- `distinct_ratio`: 異なる選択手の数 ÷ 決定数です。

合法手の無い局面は数えません。局面の手数は、列の添字とします。`mark_pareto_frontier` は、両方の指標で他に支配されない方式に `pareto_optimal` を付けます。`strength_decisions` が0の行は前線に入れません。

退けた案は次のとおりです。

- 各方式の記録の `regret` を平均する案。Evaluator Mix や葉の雑音では自分の評価が基準になり、後悔がほぼ0になって比較できないためです。
- 選んだ1手の後悔を使う案。確率分布が分かるため、期待値の方が抽選の偶然に左右されません。
- Rating を強さにする案。対局が必要です（依存: #351）。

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

`disagreement_score` と `move_rarity_scores` は純粋関数だけです。R6 の評価器の並びへの接続と、R10 の rare_move の重みへの組み込みは後続の作業で、対局や定跡の読み込みには依存しません。

## 未達と後回し

Issue #352 の完了条件21件のうち、次は未達です。依存先の Issue 番号を併記します。

- 探索族（Alpha-Beta 以外の MCTS などの探索量の乱数化）は未実装です（依存: #210）。R8 はαβ探索の深さだけです。
- 共通 Strategy・Game Adapter への接続は未実装です（依存: #208、履歴と終局判定は #217）。
- Median-Band Random との比較は未実装です（依存: #354）。
- RandomAvoid の専用の悪手ラベル・evaluator variant との統合は未実装です（依存: #207）。R1 は評価値の閾値だけです。
- 対局ハーネスへの接続（登録した個体を対局に使う処理）は未実装（依存: #208、#351 の対局ハーネス、対局評価）。
- #323 の画面（dashboard）は未実装（依存: #323 の画面基盤）。本設計は JSON の記録と指標の値までです。
- #351 の MINOR との比較は未実装（依存: #351 の coverage-aware の方式と対局評価）。
- 定跡の読み込みは未実装（依存: 定跡のファイル形式と読み込み。`detect_branch_plies` は手数ごとの定跡手の数の列を受け取り、2手以上の手数を分岐点として返す純粋部分。その結果を R12 の `branch_plies` に渡す接続も後続）。
- 実際の棋譜を使う Strength × Diversity のベンチマークは未実装（依存: 対局の実行と学習済み評価。局面の数も未決、#352）。
- AI creation tool の GUI は未実装（依存: #323 の画面基盤。`component_catalog_json` は対応表の JSON まで）。

初期値（悪手の閾値・人格の重み・整数化の倍率 100）は、Issue #352 の番号つきで実装に書いています。実測後に決めます。

## 仕様不足（#352）

実装着手仕様 v2 に対して、次の項目は仕様が足りないため推測で決めていません。決めるまで実装と試験はしません。

- 取消（停止要求）: 試験項目に「取消」がありますが、停止要求の受け方と、取消時に手を返すか記録を残すかが未定です。現在の選択器には取消の仕組みがありません（探索量の上限 `node_limit` だけです）。
- 先後反転: 試験項目に「先後反転」がありますが、どの量が反転すると期待するか（評価の符号、候補の順序、確率分布）が未定です。既存の符号規則（手番側の視点）は `not_minus` と同じですが、反転時の期待値は定めていません。
- 千日手・入玉宣言・持将棋の扱い: 合法手が無い局面（詰み）の試験は追加しました。千日手と入玉宣言は選択器の対象外で、扱いが未定です。
- 同点の規則: Softmax（T=0）と Top-K は同点を生成順（添字の小さい順）で扱います。同点を均等に扱う規則は仕様に無いため、この規則は仮です。
- DatasetValue の正規化・重み、R6 の disagreement、R10 の希少度: 「正規化と重み」の節の仮の定義を使います。実測の根拠が無いため変えていません。
- 局面数・対局の数・定跡の形式: 実棋譜のベンチマークと定跡の読み込みの範囲が未定です（「未達と後回し」を参照）。

## Registry 登録

`make_random_family_participant` と `register_random_family_participant`（`tools/random_family/include/kadoka/random_family/random_family_registry.hpp`）が、R0〜R12 の各方式を [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md) の個体にします。

- 個体の種別は classical、層は raw、family と model_id は方式の機械名（`pure_*_v1`）、model_version は `v1` です。
- `search_config_hash` は global_seed を含む全パラメータから作ります。`participant_id` と `game_id` は対局ごとの値なので個体IDに含めません。
- 設定は選択器で検証し、範囲外は `invalid_argument` にします。同じIDの二重登録も拒否します。
- 対局への接続は #351（MINOR との比較）、画面は #323 の後続です。

## 検証

- 単体テスト: `kadoka_random_family_test`（`tests/random_family_test.cpp`）が、一様・seed 再現・Softmax・Top-K・Rank・Epsilon・RandomAvoid・段階・探索量・重み・人格・序盤・分岐・記録・予算・DatasetValue の部品（一意な局面・辺）・乱数源の注入・根と葉と着手選択の指定・期待後悔・指標・不正入力・詰みの局面（合法手なし）の空の記録、先後反転で候補が各手番の合法手と一致することを検証します。
- Registry 登録: `kadoka_random_family_registry_test`（`tests/random_family_registry_test.cpp`）が、13方式のIDの一意性と再現性、対局ごとの識別子が ID に入らないこと、二重登録と範囲外の拒否、保存形式の往復を検証します。
- 実行: `cmake -S . -B <build> -DBUILD_TESTING=ON` の後、`ctest -R random_family`。

## 関連資料

- 実装: `tools/random_family/include/kadoka/random_family/random_family.hpp`、`tools/random_family/src/random_family.cpp`。Registry 登録: `tools/random_family/include/kadoka/random_family/random_family_registry.hpp`、`tools/random_family/src/random_family_registry.cpp`。
- 評価の基盤: `tools/alpha_beta/`（`AlphaBetaSearch`、`make_evaluator_from_spec`）。
- 比較の基準: [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[移動選択 v1](../training/MOVE_SELECTOR_V1.md)。
