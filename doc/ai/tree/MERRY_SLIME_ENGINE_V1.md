# 賢者メリースライム Engine 骨格 v1

- 目的: 評価・事前確率などの部品を交換可能に統合する最小Engine骨格と、randomizer=0の決定論経路の仕様を定めます。
- 状態: v1 骨格（Issue #16）。時間・推論回数・確信度による停止と、履歴つき探索（#217）による根の千日手の規則裁定まで接続しました。残りは後続段階です（後述）。
- 最終確認日: 2026-12-28

## 要約

`MerrySlimeEngine` は `Engine::search(Position, SearchLimits)` と履歴つき `Engine::search(SearchRequest)` を実装し、根の合法手ごとに複数の `RootScorer`（と任意の `PriorProvider`）の出力を既存の `WeightedFusion` で統合します。履歴つき探索では、着手後の局面が千日手の4回目なら、規則由来の固定値（引き分けは0、連続王手の反則負けは負け、相手の反則は勝ち）を統合より優先します。最終選択は既存の `ArgmaxSelector`（randomizer=0）または `NearBestRandomizer`（randomizer>0）が担い、探索本体はランダム化しません。合法性は Core（`generate_legal_moves`）を正本とします。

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

## 履歴つき探索（#217 の接続）

`MerrySlimeEngine` は `history_aware()` を true にし、`search(const SearchRequest&)` を実装します。履歴は読み取り専用で受け、既存の互換アダプタと同じ規則（履歴が空、または末尾が探索対象の局面と一致しない場合は `std::invalid_argument`）で検証します。

- 根の各合法手について、履歴の末尾に着手後の局面を足し、既存の `adjudicate_repetition` で裁定します（判定規則は複製しません）。履歴が3局面未満なら判定を省きます（同一局面の4回目は履歴3局面と子局面で成立するため、結果は変わりません）。
- 4回目の出現が引き分けなら値は 0、連続王手の反則なら、根の手番側が反則した場合は負け（固定値の負）、相手が反則した場合は勝ち（固定値の正）とします。固定値は詰みの基準点（`kMateScore`）を統合値の単位へ換算した値です。
- 規則値の候補は部品（`RootScorer`・`PriorProvider`）を呼ばず、統合より優先します。件数は `telemetry().rule_decided` に記録します。
- 履歴なしの `search(position, limits)` は千日手の規則値を使いません（`rule_decided` は 0）。
- 設定hashに `rep=v1`（規則値の版）を含めます。

限界として、千日手の裁定は根の候補だけです。alpha-beta の子ノードの内部では千日手を見ないため、探索木内部の千日手は後続段階で扱います（#16）。また、#217 の `adjudicate_search_path` は main に未取り込みのため、本実装は同じ連結（履歴 + 子局面）と同じ裁定を直接行います。

## randomizer と決定論モード

- `randomizer = 0`: 最高点（同点は先頭）を選ぶ完全決定論です。seed に依存しません。
- `randomizer > 0`: 最高点から `near_best_threshold` 以内の同等集合の中だけで確率選択します。明確な差では不発です。
- seed は設定から注入し、呼び出しごとに seed から乱数源を作り直すため、同じ入力・同じ seed なら同じ手になります。
- `DeterminismLevel::Logical`: 同一 build・同一設定で同一結果。`Strict`: 時間上限を無視する検証用です。v1 は単一スレッドです。
- `telemetry()` が停止理由・設定 hash・randomizer 発動の有無を返します。

## テスト

`tests/merry_slime_engine_test.cpp`: 部品差し替え、統合、randomizer=0 の再現性、固定 seed の再現性と同等集合内選択、明確差での不発、cancel・時間上限・Strict、不正設定。履歴つき探索として、同一局面の4回目が引き分けになり部品の高評価より劣ること、連続王手をしている側の4回目が負けになること、相手の連続王手の4回目が勝ちになること、履歴の不正（空・末尾不一致）の拒否、短い履歴が履歴なしと同じ結果になることを確かめます。

加えて次を確かめます（Issue #16 の完了条件「tests」の補強）。

- 終局（合法手が無い局面）: 探索せず投了を返し、停止理由 `no_legal_moves`、候補 0 件になること（`test_terminal`）。
- 同点（全候補が同値）: randomizer=0 では合法手の列挙順の先頭を選び、seed を変えても同じ手になること（`test_tie_order`）。
- 全部品の失敗: 情報に `fallback=first_legal` が残り、失敗数が候補数と一致し、停止理由は `complete` のままであること（`test_all_failed_info`）。

## NNUE風 value（PriorProvider 実体）

`tools/merry_slime/.../nnue_value_prior.hpp`: 小さい単層NNUE風value（CPU・float）。特徴量は手番側視点の盤（相対色2×駒種14×81マス）と持ち駒（2×7）で、clipped ReLU の後に出力重みで内積します。`NnueWeights::load`（テキスト形式 `KMNNUE1 <hidden>`）で重みを読み込みます。学習は行いません。`NnueValuePrior` は着手後の局面の評価を符号反転して根視点の `FusionInput` にします。加算順が固定のため、同一build・同一入力で同じ値です。テストは `tests/merry_slime_nnue_prior_test.cpp`（往復・不正入力・再現性）です。Expert・Novelty・Scout の実体は main に無く、Issue #16 の後続段階です。

## 評価の合成（2026-12-28、Issue #16）

`CompositeEvaluator`（`composite_evaluator.hpp`）は、`ScoreFusion` と同じ scale・weight・confidence を構築時に係数へ解決し、αβの葉で使う `Evaluator` にします。`WeightedFusion` の結果×100との差が 0.5 以下であることを `tests/merry_slime_composite_evaluator_test.cpp` で確かめます。値は ±`kMateScore`/2 に収めます。

| 案 | 判定 | 理由 |
| --- | --- | --- |
| 葉で `WeightedFusion` を呼ぶ | 退けます | ノードごとに入力列の確保が必要です |
| 整数重みの `WeightedEvaluator` を使う | 退けます | scale と confidence を表せず、正規化が一致しません |
| 係数へ解決した合成評価 | 採用 | 同じ設定を使え、ノードごとの確保がありません |

## 根の探索器と手法の切り替え（2026-12-28、Issue #16）

- `AlphaBetaRootSearcher`: αβ探索 v2 の MultiPV で、根の全候補を正確な値と PV つきで返す `RootSearcher` です。履歴があれば木の内部の千日手も裁定します。全候補の正確な値を求めるため、根の枝刈りは効きません。
- `AlphaBetaScorer` は `SearchOptions` の `pvs`・`quiescence` を受け取れます。部品名に `+pvs`・`+qs4` が付き、設定hashで区別します。

## 停止判定の検査

`tests/merry_slime_stop_gate_test.cpp`: 上限なしで常に継続すること、時間上限が時間停止として働くこと（9msで継続・10msで停止）、負の上限が即時停止になることを、偽の時計で確かめます。

## テスト（停止条件）

`tests/merry_slime_stop_gate_test.cpp` は推論回数停止（2で継続・3で停止）、確信度の連続判定（欠損で連続が途切れること）、規則なしで継続することを確かめます。`tests/merry_slime_engine_test.cpp` は推論回数上限で評価候補が3件になること、確信度停止で候補評価前に止まり合法手の先頭に戻ること、不正な上限・閾値が拒否されること、設定hashが停止条件で変わることを確かめます。

## 未達（後続、Issue #16）

- 確信度の根拠は現状「深さ」と「最善・次点差」だけです。政策エントロピー・engine disagreement・結果整合度などの根拠は、利用側の算出器が揃った後段で追加します（#16）。
- NNUE重みの学習と配布（#16）。
- TT・aspiration window（#16）。静止探索と PVS は αβ探索 v2 に実装済みです（既定は無効）。
- `MerrySlimeEngine` の探索経路の千日手は、根の候補だけを裁定します。木の内部も裁定する `AlphaBetaRootSearcher` は、Engine へ組み込んでいません（#16）。
- MLモデル接続・定跡実体（PriorProvider の実体）・Expert/Novelty/Scout の差替え部品（#16）。
- Dataset Registry 連携・ベンチ昇格ゲート（#16）。

## 継続実装の経緯と選定（2026-12-25、Issue #16）

### 採用した枝と理由

`origin/claude/ai-issue-16-w49-1798020509`（14 commit、main の祖先）を採用しました。Issue #16 系の枝のうち、停止条件・確信度の接続・NNUE風 value・履歴つき探索（根の千日手の規則裁定）まで含むのが最も進んでいたためです。作業枝は `claude/ai-issue-16-cont-w49-1798300000` です。

退けた案:

- `origin/claude/ai-issue-16-nw7-1797788419`（13 commit）: 履歴つき探索（750358c）を含まないため退けました。
- `origin/claude/ai-issue-16-cont-1798200000`（c640bec）: `decision_confidence` の独立実装（v1）を含みますが、Engine 骨格が 9a3044b 時点の別系統で、停止条件・NNUE・履歴つき探索を含みません。両者を統合すると Engine 本体の二重実装になるため、今回は統合せず、`decision_confidence` を後続で比較する候補として残します（#16）。

### 既定値（仮の値は #16）

| 設定                       | 既定値           | 備考                                                      |
| ------------------------ | ------------- | ------------------------------------------------------- |
| `depth`                  | 2             | 候補ごとの探索深さ（#16 仮の値。ablation で再決定）                        |
| `node_limit_per_candidate` | 20000         | 候補ごとのノード上限（#16 仮の値）                                    |
| `randomizer`             | 0.0           | 完全決定論（既定は乱数を使わない）                                       |
| `near_best_threshold`    | 0.3           | 同等とみなす統合スコア差（歩1枚約1.0の単位。#16 仮の値）                          |
| `seed`                   | 1             | randomizer>0 のときだけ使う（対局設定から注入）                           |
| `determinism`            | Logical       | Strict は時間上限を無視する検証用                                     |
| `calibration_version`    | "v1"          | 統合方式の版（設定hashに含む）                                        |
| `inference_limit`        | 無効（nullopt）   | 必要時だけ有効化（#16）                                           |
| `confidence_stop`        | 無効（nullopt）   | 閾値・連続回数は利用側が指定（#16。深さだけの v1 式では浅い探索で低い値になる）          |

既定値は学習や対局の実測で決めていません。最善値への調整は、固定局面ベンチとリーグ A/B（後続段階）で決めます（#16）。

### 部品の障害隔離（今回の追加）

`RootScorer` と `PriorProvider` が例外を投げた場合、その呼び出しを候補単位の欠損（`value` が空）として扱い、探索は続けます。件数は `telemetry().provider_failures` に記録します。全部品が失敗した候補は統合から外れ、候補が残らなければ合法手の先頭を返します（#16）。試験は `tests/merry_slime_engine_test.cpp` の `test_provider_failure` です。期限切れの部品は `SearchStopGate` の時間上限で止めます。

### 今回の作業範囲と未実装（依存先）

完了条件のうち、依存の無い部分（統合 I/F・決定論モード・障害隔離・試験・設計書）を実装・確認しました。以下は依存先があるため未実装です。

- 先後反転の Core ヘルパー: `Position::color_flipped()`（盤を180度回転し、駒の色・持ち駒・手番を入れ替えます）を実装し、`tests/position_color_flip_test.cpp` で確かめました（回転の位置、持ち駒と手番、2回反転の戻り）。
- 先後反転の対称性試験（メリースライムの探索結果が反転した局面で写ること）は未実装です。対称な評価部品（駒割・玉の安全度など）を決めてから行います（#16）。
- 候補単位の `Evidence{value,bound,proof,cost,version}` 契約: #443 の ExpertEvidence が main に無いため、現状は `FusionInput`（value・scale・weight・confidence）だけで統合します。依存先は #443 です（#16）。
- StrategyEngine・Game Adapter・Manifest との統合（依存先）
- 学習との統合、ML 学習（#66 の学習基盤と実行器が前提。Issue の非対象でもあります）
- 定跡 DB・PriorProvider の実体（OpeningProvider、定跡 DB 本体は Issue の非対象）
- Dataset Registry 連携、train/validation/benchmark/league_eval の混入防止試験（依存先）
- 固定局面 benchmark とリーグ A/B 昇格ゲート（依存先）
- `decision_confidence` の統合（上記の退けた案の扱い）

## 仕様不足（#16）

### 決定: 探索 I/F（2026-12-25）

探索 I/F は、次の2層に決めます。型とアダプタは実装済みで、Engine への組み込みは未実装です（「実装範囲と残り」を参照、#16）。

1. 対局実行との接続は、既存の `shogi::Engine::search(const shogi::SearchRequest&)`（#217）だけを使います。新しい対局用 I/F は作らず、`Engine` と `SearchResult` は変えません。木探索（UCT・PUCT、#45）を単独で対局させる場合は、その探索器が `Engine` を実装し、探索ループと逆伝播を自分で持ちます。このため Merry Slime の実装を待たずに接続できます。
2. Merry Slime の内部で探索器を差し替える境界は、根の候補をまとめて返す `RootSearcher` にします。現在の `RootScorer`（1手ずつ評価）は残し、`RootScorer` の列を順に呼ぶアダプタを `RootSearcher` の最初の実装にします。予算を根の手の間で配分する探索（木探索、反復深化の MultiPV）は、`RootSearcher` を直接実装します。

#### `RootSearcher` の契約

| 区分 | 内容 |
| --- | --- |
| 入力 | 局面、`SearchLimits`、読み取り専用の履歴（`search_impl` と同じく空でもよい）、根の合法手の列（Core の生成順）、中断旗 |
| 出力 | 状態（`Complete` または `Aborted`）、根の候補の列、探索ノード数 |
| 根の候補 | 手、`score_fusion::FusionInput`（根の手番視点の value・scale・weight・confidence）、境界種別（exact・lower・upper・estimate）、完了した深さ、ノード数（任意）、PV |
| 識別 | `name()` が部品名と版を返し、設定 hash に含めます |

- 候補は入力の合法手だけで、重複しません。返さない手は欠損として扱います。
- 中断した反復の値は混ぜません。`Aborted` の場合は、最後に完了した反復の候補だけを返します（無ければ空です）。空の場合の fallback は Engine 側が決めます。
- 中断は、`SearchLimits` と中断旗で伝えます。停止理由の記録は Engine 側の telemetry が持ちます。
- 合法性と千日手の規則は Core が正本です。根の規則値は、これまでどおり Engine 側で探索器より優先します。探索木の内部の履歴は、入力の履歴に探索経路を足して扱います（#217）。
- 事前確率（定跡・ML policy）は、引き続き `PriorProvider` を使います。
- 尺度が違う値（UCT・PUCT の平均価値は `[-1, 1]`、αβ は cp 相当）は、版つきの校正で scale を定めるまで同じ統合に入れません。境界が lower・upper の値は、点推定として扱いません。

#### 比較した案

| 案 | 根拠 | 既存契約との整合 | #217 への依存 | #208 への依存 | 判定 |
| --- | --- | --- | --- | --- | --- |
| A: `Engine` と `RootScorer` だけを使う | 追加の型が要りません | 変更なし | 使います | なし | 退けます |
| B: 外側は `Engine`、内側に `RootSearcher` | Root MultiPV contract と Stop semantics の要求を満たします | 共有契約は変更なし | 使います（main に取り込み済みの `SearchRequest`） | なし | 採用 |
| C: 共有の `Engine`・`SearchResult` に根の候補列を足す | 全探索 AI が同じ詳細結果を返せます | 全 Engine に影響します | 使います | なし | 退けます |
| D: #208 の `Strategy::rank` を使う | ゲーム横断で差し替えられます | 将棋の Adapter が必要です | 履歴は Adapter 側に持つ必要があります | あり（main に未取り込み） | 退けます |

退けた理由は次のとおりです。

- A: `RootScorer` は1手ずつ呼ぶため、木探索のように根の手の間で予算を配分できません。境界種別、完了した深さ、PV も返せず、confidence や統合の要求を満たせません。
- C: 本書の「外部の既存 `SearchResult` は互換維持し、詳細結果は telemetry または extended result」という方針に反します。
- D: `Strategy::rank` は順位表（手、score、confidence）だけで、境界種別、深さ、PV を持ちません。#208 の確定を待つと依存が増えます。将棋の Adapter ができた後で、`Engine` を `Strategy` に包むことはできます。

#443 の `Evidence`（proof・cost・version）は、この決定に含めません。必要になった時は根の候補に項目を足し、対局実行との接続は変えません（#443）。

### 実装範囲と残り（2026-12-25、#16）

実装したものは次のとおりです。

- `tools/merry_slime/include/kadoka/merry_slime/root_searcher.hpp` と `src/root_searcher.cpp`: `RootSearcher`、入出力の型、`RootScorer` の列を順に呼ぶ `ScorerRootSearcher`。
- `tests/merry_slime_root_searcher_test.cpp`: 候補の並び、中断旗と時間上限、`MerrySlimeEngine` との一致、不正な引数。

`ScorerRootSearcher` の扱いは次のとおりです。

| 項目 | 扱い |
| --- | --- |
| 複数の部品 | 値を返した部品が2つ以上なら加重平均し、値=平均、scale=1、weight=有効重みの合計にします。後段で prior と加重平均しても結果は変わりません（丸め誤差を除きます） |
| 境界と深さ | 境界は `Estimate` です。完了した深さは、`RootScorer` に指定した深さを記録します |
| PV とノード数 | PV は根の手だけです。`RootScorer` はノード数を返さないため、空にします |
| 中断 | 反復は1回だけなので、途中で中断した場合の候補は空です |
| 部品の例外 | 欠損として扱い、出力の `provider_failures` に数えます |

残りは次のとおりです（#16）。

- `MerrySlimeEngine` は、まだ `RootSearcher` を呼びません。組み込みでは、推論回数と確信度の停止（候補ごとに Engine 側で判定）、千日手で規則値が決まる手を部品に渡さない処理、中断時の fallback（現在は途中まで評価した候補を使います）の扱いを決める必要があります。
- 反復深化の MultiPV は `AlphaBetaRootSearcher` が直接実装します。木探索（UCT・PUCT）の `RootSearcher` はありません。
