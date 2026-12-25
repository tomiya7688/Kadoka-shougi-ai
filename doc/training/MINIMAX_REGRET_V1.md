# 後悔を最小化する選択（Minimax Regret）（v1）

- 目的: 未来の場合（scenario）ごとに「その場合に分かっていれば選べた最善」との差（後悔）を行列にし、最大後悔を最小化する候補手を選ぶ計算の交換可能な部品の仕様を定めます。Issue #374「若者よ、前だけ向いて歩け」の中核です。
- 状態: 実装済み（計算の核、場合の生成、Core（#217）アダプタ、学習の入口、Pure/Reference 登録、局面単位のベンチマークの入口を、テスト付きで CMake に登録済み）。#323 のヒートマップ、対局によるベンチマーク、学習データの生成などの後続は「完了条件の状態」の表に残します。
- 最終確認日: 2026-12-25
- 親ページ: [着手選択器（Move Selector）の共通I/Fと2方式（v1）](MOVE_SELECTOR_V1.md)
- 関連: [危険度を重視する探索戦略（最悪ケース・CVaR）（v1）](RISK_SEARCH_STRATEGY_V1.md)（応手評価の厳しい側を見る別の方式）

> **この文書は日本語正本（canonical document）です。**

## 要約

通常の評価は「良い手」を選び、最悪ケースは「最も悪い結果」を避けます。本方式は、場合ごとに後知恵最善（その場合の候補手の評価の最大）を求め、候補手ごとの差を後悔として数えます。後悔の最大が最も小さい候補手を選びます（Minimax Regret）。

```
後知恵最善(s)  = max_c v(c, s)
後悔(c, s)     = 後知恵最善(s) - v(c, s)
最大後悔(c)    = max_s 後悔(c, s)
選択           = argmin_c 最大後悔(c)
```

評価値は手番側から見て高いほど良いとします。後悔は各場合の最善との相対差なので、全候補が負けている局面でも、全候補が勝っている局面でも、見逃した機会を比べられます。

## 範囲

- 対象（実装済み）:
  - 核: Scenario の型、評価値行列（欠損を含む）、後知恵最善、後悔、もっともらしさの絞り込み、後悔の集約方式（最大・期待・CVaR・頑健）、候補手の選択、anytime の区間による絞り込み、対局後の実現後悔と較正（calibration）の要約。
  - 場合の生成（ScenarioGenerator）: 評価器と相手方策の直積から、候補手の間で共有する場合を作る。
  - Core（#217）アダプタ: 盤面の合法手・着手・終局判定から、候補手×場合の評価行列を作る。
  - 学習の入口（RegretPredictor）: 特徴から実現後悔を予測する線形（リッジ）回帰。
  - Pure/Reference 登録: `pure_minimax_regret_v1` と参照 2 件。
  - 局面単位のベンチマークの入口。
- 後続（未実装。Issue #374 の完了条件として残す）: #323 のヒートマップ（GUI。境界が未確定のため別の単位）、千日手など履歴に依存する終局と深い探索木（#217 の後続）、ensemble・探索深さ・持ち時間などの追加因子、学習データ（対局後の実現後悔）の生成、Pure 名簿（FIRST_LEAGUE_ROSTER）への追記、`pure_regret_predictor_v1`・`pure_anytime_regret_search_v1`・`pure_scenario_regret_v1` の登録、対局によるレーティングの比較。

## 構成

| 部品                                                        | 場所                                                                          | 役割                                                                                               |
| --------------------------------------------------------- | --------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------ |
| `Scenario`                                                | `tools/minimax_regret/include/kadoka/minimax_regret/minimax_regret.hpp`     | 場合の識別子・確率・もっともらしさ（Scenario contract）                                                             |
| `RegretMatrix`                                            | 同上                                                                          | 候補手×場合の評価値。未設定は欠損として保持し、ゼロ補完しない                                                                  |
| `plausible_only`                                          | 同上                                                                          | もっともらしくない場合・確率の下限未満の場合を除く（plausibility filter）                                                   |
| `hindsight_best` / `regret`                               | 同上                                                                          | 場合ごとの後知恵最善と後悔（HindsightOracle）                                                                   |
| `RegretCriterion` と4方式                                    | 同上                                                                          | `MinimaxRegretCriterion`・`ExpectedRegretCriterion`・`CvarRegretCriterion`・`RobustRegretCriterion` |
| `select_regret`                                           | 同上                                                                          | 方式で各候補手を集約し、最も小さい候補手を選ぶ                                                                          |
| `anytime_minimax_regret`                                  | 同上                                                                          | 後悔の区間から、途中の状態で使える最良候補と確定の有無を返す                                                                   |
| `realized_regret` / `calibrate_regret`                    | 同上                                                                          | 対局後の実現後悔と、予測との較正の要約                                                                              |
| `ScenarioFactor` / `OpponentFactor` / `ScenarioGenerator` | `tools/minimax_regret/include/kadoka/minimax_regret/scenario_generator.hpp` | 評価器と相手方策の直積から場合の一覧を作る                                                                            |
| `build_core_regret_matrix`                                | `tools/minimax_regret/include/kadoka/minimax_regret/core_adapter.hpp`       | Core（#217）の合法手・着手・終局判定から評価行列を作る                                                                  |
| `RegretPredictor` / `regret_features`                     | `tools/minimax_regret/include/kadoka/minimax_regret/regret_predictor.hpp`   | 特徴から実現後悔を予測する学習の入口                                                                               |
| `pure_regret_entries` / `make_pure_regret_criterion`      | `tools/minimax_regret/include/kadoka/minimax_regret/pure_registry.hpp`      | Pure/Reference の機械名と集約方式の対応                                                                      |
| `run_regret_benchmark`                                    | `tools/minimax_regret/include/kadoka/minimax_regret/benchmark.hpp`          | 局面単位で、後悔による選択と期待値・最悪値による選択を比べる                                                                   |

ソースは `tools/minimax_regret/src/` の各 `.cpp` です。CMake の対象は次のとおりです。

- `kadoka_shogi_minimax_regret`（核のライブラリ）と `kadoka_minimax_regret_test`（CTest 登録）。
- `kadoka_shogi_minimax_regret_ext`（場合の生成・Core アダプタ・学習器・登録・ベンチマーク。Core（`kadoka_shogi_core`）に依存）と `kadoka_minimax_regret_ext_test`（CTest 登録）。

## 方式

### 後悔の集約

候補手ごとの後悔の列（場合ごと）を、1つの値（小さいほど良い）にまとめます。

| 方式（name）                           | 値                    | 使い方                                                                      |
| ---------------------------------- | -------------------- | ------------------------------------------------------------------------ |
| Minimax Regret（`minimax_regret`）   | 後悔の最大                | 公式の既定。低確率の場合にも強く反応する                                                     |
| Expected Regret（`expected_regret`） | 確率で重み付けした後悔の平均       | 場合の確率を使う。確率の合計が0以下なら `aggregate` は拒否し、`select_regret` は選ばず `nullopt` を返す |
| CVaR Regret（`cvar_regret`）         | 後悔の大きい側 alpha の割合の平均 | 件数は alpha × 件数を切り上げ、少なくとも1件。alpha = 1 は平均                                |
| Robust Regret（`robust_regret`）     | 平均 + lambda × 母標準偏差  | 後悔の不確かさを加える。lambda = 0 は平均。Pure 登録には含めない                                 |

### もっともらしさの絞り込み

`plausible_only(matrix, min_probability)` は、`plausible` が false の場合と確率が `min_probability` 未満の場合を除きます。絞り込みは選択より前に行います。あり得ない相手手に最大後悔が支配されるのを防ぎます。

### 欠損の扱い

評価値が未設定のセル（欠損）は、0で補いません。場合（列）に欠損が1つでもあれば、その場合の後知恵最善は未定（`nullopt`）とします。後知恵最善が未定なら、その列を使う後悔は全候補手で定まらないため、`select_regret` は候補手を1つも選びません（`nullopt`）。

- 途中キャンセルの行列は欠損を含む列が残るため、`select_regret` は選択しません。途中の区間から選ぶ場合は `anytime_minimax_regret` を使います。

### 同点

同点は先の候補手を残します。候補手が1つも使えないとき（場合が無い、欠損を含む列がある、または期待後悔で確率の合計が0）は `nullopt` を返します。

### 判断の記録（#374 のコードレビュー指摘への対応）

- 欠損の扱い: 精度を優先し、欠損を含む列の後知恵最善を未定にする。退けた案は、欠損を除いて最大を取る（真の最善が欠けると欠損の無い候補が後悔0で選ばれる）と、欠損を0で補う（欠けた候補が有利に見える）です。
- 期待後悔の確率合計0: 選択を `nullopt` にし、`select_by_value` の期待値と同じ扱いにする。退けた案は、`aggregate` を optional 返しにする（既存 API を壊す）と、例外を捕まえて `nullopt` にする（別の例外まで隠す）です。
- ベンチマークの既定値: 初期値として #374 を付け、確定の測定を初期値の表に書く。退けた案は、測定が無いまま既定値を確定する（根拠が無い）と、既定値を無くして必須引数にする（既存の初期値の説明が崩れる）です。
- 学習器の特異判定: 係数の最大絶対値 × 次元 × 機械イプシロンの相対しきい値を使う（#374）。退けた案は、絶対しきい値をさらに小さくする（尺度が変わると再発する）と、特徴を正規化する（学習器の入出力の意味が変わる）です。

### anytime の区間

各セルの後悔を `[lower, upper]` の区間として渡します。

1. 候補手ごとの最大後悔の区間を求めます（下限の最大、上限の最大）。
2. 他の候補手の上限より下限が大きい候補手は、Minimax Regret で選ばれ得ないため除きます。上限が全体で最小の候補手は必ず残るので、残りが空になることはありません。
3. 残りのうち上限が最小の候補手を `best` とします。
4. 他の残りの下限が `best` の上限以上なら `settled` を true にします。そのとき `best` は他より悪くないと確定します。

時間切れの時は `best` と `remaining` を返します。`settled` が false なら、まだ確定していないことを示します。

### 実現後悔と較正

対局後は `realized_regret(後知恵最善, 指した手の評価値)` で各着手の後悔を求めます。`calibrate_regret` は、対局中の予測後悔と実現後悔の平均と平均絶対誤差を返します。予測と実現が合うほど誤差が小さくなります。

## 場合の生成（ScenarioGenerator）

- 因子は2種類です。評価器（`ScenarioFactor`: 名前・重み・もっともらしさ）と相手方策（`OpponentFactor`: 方策・重み・もっともらしさ）。
- 場合は、評価器を外側、相手方策を内側にした直積です。ID は `evaluator=<名前>/opponent=<方策名>` とします。方策名は `no_reply` と `adversarial_reply` です。
- 確率は、組の重みの積を全組の重みの合計で割った値です。組の plausible は、両方の因子が plausible のときだけ true です。
- 場合は候補手の間で共有します。候補手ごとに場合を作り直さないため、欠損は生じません。

## Core（#217）アダプタ

- 候補手は、根の局面の合法手（`generate_legal_moves`）です。候補手ごとに着手後の局面を作り、場合ごとに評価します。
- `NoReply`: 着手後の局面を評価します。
- `AdversarialReply`: 相手の合法応手ごとに評価し、その最小を値にします。根の手番側から見て最も悪い応手を、相手が指すとみなします。相手に応手が無い局面は、着手後の局面をそのまま評価します。
- 評価値は、評価器が根の手番側から見た値として返します（符号の責任は評価器）。
- 終局: 根の局面が詰みや手無しなら候補手は空になり、選択は `nullopt` です。終局判定は `adjudicate_terminal_position` の結果を `terminal_status` として返します。
- 取消: 候補手の評価の間に取消が要求されたら、残りの候補手は欠損のまま止めます。欠損はゼロ補完しません（`complete` が false になります）。
- 未接続（後続）: 千日手など履歴に依存する終局（#217 の後続）と、深い探索木（#217 の後続）。本版の探索木の深さは2（自分の着手と相手の応手）です。

## 学習の入口（RegretPredictor）

- 特徴は `regret_features` が作ります。候補手の評価値、場合の後知恵最善、場合の確率の3つです。欠損は特徴にしません（拒否します）。
- 目的変数は実現後悔（`realized_regret`、対局後に求める値）です。
- `fit` は切片つきのリッジ回帰です。切片は罰則の対象外です。正規方程式をガウス・ジョルダンの消去法で解きます。罰則が 0 で行列が特異なら拒否します。特異の判定は相対しきい値（係数の最大絶対値 × 次元 × 機械イプシロン）で行い、特徴の尺度（例えば 1e-7 程度）によって誤判定しません（#374）。
- `predict` は学習後だけ使えます。未学習の呼び出しは拒否します。
- 学習データ（対局を再解析して作る実現後悔）の生成は後続です。本版では `calibrate_regret` で予測の較正を測ります。

## Pure/Reference 登録

| 機械名                       | 表示名                            | 集約方式                       | 役割  |
| ------------------------- | ------------------------------ | -------------------------- | --- |
| `pure_minimax_regret_v1`  | Tomiya pure minimax regret AI  | `minimax_regret`           | 主担当 |
| `pure_expected_regret_v1` | Tomiya pure expected regret AI | `expected_regret`          | 参照  |
| `pure_cvar_regret_v1`     | Tomiya pure cvar regret AI     | `cvar_regret`（alpha = 0.2） | 参照  |

- 機械名から方式を作るのは `make_pure_regret_criterion` です。未登録の機械名は拒否します。
- 初期値は `kReferenceCvarAlpha = 0.2` だけです。既存の既定値（λ、plausible_only の既定）は変更していません。本版で新たに置いた既定値は、この初期値とベンチマークの既定値だけです。
- 第1次リーグの名簿（`doc/development/FIRST_LEAGUE_ROSTER.md`）への追記は後続です（名簿の数の確定が必要なため）。

## ベンチマーク（局面単位の入口）

- `run_regret_benchmark` は、局面ごとに評価行列を作り、次を比べます。
  - Minimax Regret、期待後悔、CVaR 後悔の選択。
  - 同じ行列の期待値による選択（同条件の期待値 AI）と、最悪値による選択（同条件の最悪ケース AI）。
  - Minimax の選択の予測最大後悔と、閾値以上の後悔を持つ場合の割合（破局率）。
  - 候補手数、場合の数、評価器の呼び出し回数（計算量）、Minimax の選択の種類数（候補手の多様性）。
- 既定値（初期値）: `plausible_min_probability = 0.0`（確率の下限を設けず、plausible フラグだけで絞ります）、`catastrophic_threshold = 1.0`（評価値の単位での初期値）。いずれも初期値で、確定の測定は下の初期値の表に書きます（#374）。設定化は #374 の後続です。
- 期待の選択（期待後悔・期待値）は、確率の合計が0なら `nullopt` になり、ベンチマークは中断しません。
- 対局によるレーティングと実現後悔は、この入口の対象外です。対局基盤（ai_league）への接続は #374 の後続です。

### 初期値の表（#374）

初期値（#374）は、確定に必要な測定が未実施のため初期値のままです。測定は対局基盤（ai_league）への接続（#374 の後続）の後に行います。

| 項目                                            | 初期値 | 理由                                 | 確定に必要な測定                                         | 状態  | Issue |
| --------------------------------------------- | --- | ---------------------------------- | ------------------------------------------------ | --- | ----- |
| `BenchmarkOptions::plausible_min_probability` | 0.0 | 確率の下限の根拠がまだ無いため、plausible フラグだけで絞る | 対局の実現後悔で、確率の下限ごとに予測の較正誤差（`calibrate_regret`）を比べる | 未実施 | #374  |
| `BenchmarkOptions::catastrophic_threshold`    | 1.0 | 評価値の単位での初期値（評価関数の単位の尺度が未確定）        | 同一の評価器で、閾値ごとの破局率と対局での実際の悪い結果の割合を比べる              | 未実施 | #374  |
| `kReferenceCvarAlpha`（参照 CVaR の alpha）        | 0.2 | 後悔の大きい側 20% を見る初期値                 | alpha を変えた対局の結果（参照 CVaR の勝率）を同一条件で比べる            | 未実施 | #374  |

## 規則

- 評価値・後悔・区間の端点は有限値でなければなりません。非有限は `invalid_argument` です。
- 確率は0以上の有限値です。負の確率は `RegretMatrix` の構築時に拒否します。
- 添字が範囲外なら `out_of_range` です。
- `CvarRegretCriterion` の alpha は 0 より大きく 1 以下、`RobustRegretCriterion` の lambda は 0 以上です。範囲外は拒否します。
- 区間の下限が上限より大きい場合は拒否します。
- 場合の生成は、因子の一覧が空、名前（評価器）や方策（相手方策）が重複、重みが負または非有限、総重みが0のときは拒否します。
- 学習器は、未学習の予測、特徴の数の不一致、特異な正規方程式を拒否します。
- 処理は純粋な計算です。乱数を使わないため、同じ入力なら同じ結果になります。

## 検査

`kadoka_minimax_regret_test`（CTest 登録、ASan・UBSan 付きで通過）で次を確かめます。

- 後知恵最善と後悔のセルが期待どおり（Issue の例の行列 A=[0,120,30] B=[40,20,50] C=[300,0,0] を含む）。
- Minimax Regret が最大後悔を最小化する手（B）を選ぶこと。
- 期待後悔と最大後悔で選択が分かれる行列で、それぞれの方式が期待どおりに選ぶこと。確率の偏りが期待後悔の選択を変えること。
- 欠損のある候補手を選ばず、ゼロ補完しないこと。全欠損で `nullopt` になること。欠損を含む列の後知恵最善が未定になり、欠損を除いた最大で誤った後悔0の候補手を作らないこと（#374）。
- 同点で先の候補手が残ること。
- もっともらしくない場合を除くと選択が変わること。確率の下限と不正な下限の拒否。
- CVaR の alpha = 1 が平均、alpha が小さいときの上側の平均、少なくとも1件を使うこと。頑健後悔の値（平均 + lambda × 母標準偏差）。
- 不正入力（非有限、負の確率、範囲外、不正な alpha・lambda、確率合計0、空の後悔）が拒否されること。確率合計0の期待後悔の選択は例外にせず `nullopt` になること（#374）。
- anytime の区間で、明らかに悪い候補手を除き、区間が重なるときは確定しないこと。場合が無いときは選ばないこと。不正な区間の拒否。
- 実現後悔と較正の平均・平均絶対誤差、件数不一致の拒否。

`kadoka_minimax_regret_ext_test`（CTest 登録、ASan・UBSan 付きで通過）で次を確かめます。

- 場合の直積の順序・確率の合計が1であること・plausible が組に伝わること。不正な因子（空、重複、負・非有限の重み、総重み0）の拒否。
- 平手の合法手が30手で候補手になること。後手番の局面でも後手の合法手が候補になること。詰みの局面では候補が空で選択が `nullopt` になること。
- 相手の最悪応手が、無反応より評価を1手分下げること。最悪応手の評価器の呼び出しが増えること。
- 取消で残りの候補手が欠損のまま残り、欠損を含む列があるため何も選ばれないこと。全候補の評価が終われば complete になること。
- 特徴が評価値・後知恵最善・確率の順になること。欠損を特徴にすると拒否されること。
- リッジ回帰が線形の目標を復元すること。罰則が重みを縮めること。未学習・特徴数の不一致・負の罰則・特異の拒否。特徴の尺度が 1e-7 程度でも罰則 0 の fit が特異と誤判定されないこと（#374）。
- Pure 登録の機械名と方式の対応、未登録の拒否、主担当（minimax）が期待後悔と違う手を選ぶこと。
- ベンチマークの結果が同じ入力で同じになること。もっともらしくない場合を除くと場合の数が減ること。確率0の plausible な場合だけが残る局面でも中断せず、期待の選択が `nullopt` になること（#374）。

## 完了条件の状態（Issue #374）

| 完了条件                      | 状態       | 内容と後続                                                                                                                                                                           |
| ------------------------- | -------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Scenario contract         | 実装済み     | Scenario の型と検証、ScenarioGenerator（評価器×相手方策）。ensemble・探索深さ・持ち時間などの追加因子は #374 の後続                                                                                                  |
| HindsightOracle           | 実装済み     | 候補手の評価値から後知恵最善を求め、Core（#217）の合法手・着手から評価行列を作る。千日手などの履歴接続と深い探索木は #217 の後続                                                                                                         |
| Regret Matrix             | 実装済み     | `RegretMatrix`、欠損の扱いを含む                                                                                                                                                         |
| Minimax Regret selector   | 実装済み     | `select_regret` と `MinimaxRegretCriterion`                                                                                                                                      |
| Expected/CVaR variants    | 実装済み     | 期待・CVaR・頑健の各方式（頑健は核にあり、登録には含めない）                                                                                                                                                |
| plausibility filter       | 実装済み     | `plausible_only` と、場合の生成の plausible の伝播                                                                                                                                         |
| uncertainty-aware regret  | 実装済み（核）  | `RobustRegretCriterion`（母標準偏差）。ensemble 評価器（#308）との接続は #374 の後続                                                                                                                 |
| anytime regret bounds     | 核は実装済み   | `anytime_minimax_regret`。探索の途中で区間を作る側は #217 の後続                                                                                                                                 |
| post-game realized regret | 核は実装済み   | `realized_regret` と `calibrate_regret`。棋譜の再解析は #374 の後続                                                                                                                         |
| RegretPredictor           | 学習の入口を実装 | 線形リッジ回帰（`fit` と `predict`）。学習データの生成（対局の再解析）は #374 の後続                                                                                                                           |
| Pure/Reference            | 登録を実装    | `pure_minimax_regret_v1` と `pure_expected_regret_v1`・`pure_cvar_regret_v1`。`pure_regret_predictor_v1`・`pure_anytime_regret_search_v1`・`pure_scenario_regret_v1` と名簿追記は #374 の後続 |
| #323 heatmap              | 後続       | GUI の作業。#323 の境界が未確定のため別の単位にする。`RegretMatrix` の値を渡せば表示できる                                                                                                                       |
| benchmark                 | 入口を実装    | 局面単位の比較（`run_regret_benchmark`）。対局によるレーティングと実現後悔の比較は #374 の後続                                                                                                                   |

## 仕様不足（#374）

Issue #374 の本文のうち、次の項目は仕様が未確定のため実装していません。推測で決めず、確定の材料が揃った後に別の作業で扱います。

| 項目 | 不足している仕様 | 扱い |
| --- | --- | --- |
| 後悔の比率（RegretRatio = Regret / max(epsilon, OpportunityRange)） | epsilon の値と、OpportunityRange（評価値の範囲）の定義が無い | 仕様不足（#374）。評価値の尺度が確定した後に決める |
| 分位の後悔（Quantile Regret、95% など） | 分位の計算方法（補間の規則）と、分位の値の既定が無い | 仕様不足（#374） |
| 場合の追加因子（時間予算の不確かさ、探索の深さ、定跡の続き） | 因子の値の定義と、場合の数の上限が無い | 仕様不足（#374）。現版は評価器と相手方策だけを因子にする |
| 出力の停止理由と固有 trace | 停止理由の種類と trace の項目・形式が無い | 仕様不足（#374） |
| 先後反転の試験 | 反転後に期待する値（同じ着手、または符号の反転など）の規則が無い | 仕様不足（#374）。期待値が決まった後に試験を足す |

次の項目は、依存先が未実装のため本版では実装しません。

| 項目 | 依存先 |
| --- | --- |
| 同じ探索木の minimax との比較 | 探索木による再評価（#217 の後続） |
| model ensemble の不一致による不確かさ | ensemble 評価器（#308） |
| 対局の再解析による実現後悔と学習データ | 対局基盤（ai_league）と棋譜の再解析（#374 の後続） |
| #323 の後悔ヒートマップ（GUI） | #323（境界が未確定） |

## 未解決事項

- 本版の評価行列は、候補手と相手の応手（深さ2）だけで作ります。探索木による再評価と千日手の扱いは #217 で決めます。
- `AdversarialReply` は、場合ごとに合法手の生成を繰り返すため、計算量が増えます。応手の結果のキャッシュは #374 の後続です。
- 区間の作り方（評価器の不確かさをどう区間にするか）は未決定です。
- ベンチマークの初期値（`catastrophic_threshold = 1.0`、`plausible_min_probability = 0.0`）と `kReferenceCvarAlpha = 0.2` は初期値です。設定化は #374 の後続です。
- 後悔の非負は行列の構築からは保証しません（後知恵最善は全候補の最大なので、通常は非負になります）。
