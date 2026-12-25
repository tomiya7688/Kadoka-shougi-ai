# RandomAvoid（悪手回避付きランダム）v1

- 目的: 明らかな悪手を除いてから一様に抽選する RandomAvoid（R1）と、全合法手から一様に抽選する Uniform（R0）を、対戦データを生成する参加者の方式として定めます。
- 状態: 一部実装（R0・R1・R2 Softmax・R3 Top-K・R4 Epsilon-Greedy・R5 Rank・Random Family の設定スキーマ・RandomnessBudget・seed 再現性・悪手評価器の差し替えを実装。評価軸の variant・残りの方式・ベンチマークは未実装）
- 最終確認日: 2026-12-23
- 親ページ: [悪手ラベル生成器 v1](BAD_MOVE_LABEL_GENERATOR_V1.md)、[着手選択器（Move Selector）の共通I/Fと2方式（v1）](MOVE_SELECTOR_V1.md)
- 関連 Issue: #207（本体）、#206（手作りの評価器。評価軸 variant の特徴量に依存）

> **この文書は日本語正本（canonical document）です。**

## 要約

RandomAvoid は、局面の合法手ごとの悪さ（`badness`）を悪手評価器で求め、閾値以上の手を悪手として除外します。残った手から一様乱数で1手を選びます。全手が悪手なら、悪さが最小の手の集合（least-bad 集合）から一様に選びます。

- 評価器は `BadMoveEvaluator` を受け取ります。評価軸を変えるには評価器を差し替えます。
- 閾値は preset（loose・standard・strict）で選びます。
- 乱数は、参加者・対局・手数・部品の識別子から決まる seed で作ります。同じ入力なら同じ手を返します。
- 結果には、除外した手・候補・確率・seed・評価器名・乱数の版を含めます（provenance）。

## 判定の規則

- 手 `m` は、次の両方を満たすとき悪手として除外します。
  - `confidence(m) >= min_confidence`
  - `badness(m) >= unsafe_threshold`
- 信頼度が `min_confidence` 未満の手は悪さを判定できないため、除外しません。
- 候補 `C` は、合法手から悪手を除いた手を入力の順に並べたものです。
- `C` が空のとき（全手が悪手のとき）は、`C` を悪さが最小の手の集合にします。同じ悪さの手は全部候補に入ります（least-bad 集合）。
- 候補から選ぶ確率は、一様に `1 / |C|` です。

## preset（悪手回避の強度）

| preset     | unsafe_threshold | 意味                                                                 |
| ---------- | ---------------- | -------------------------------------------------------------------- |
| `loose`    | 0.8              | 重大な悪手（悪さ 0.8 以上）だけ除く。回避は弱い                      |
| `standard` | 0.5              | `SafetySelectionConfig` の既定値と同じ。回避は中くらい               |
| `strict`   | 0.2              | 小さな悪さでも除く。回避は強い                                       |

- `min_confidence` の既定値は 0 です。
- standard の 0.5 は既存の既定値に合わせました。loose と strict は、そこから対称に 0.3 ずつ離しています。
- 閾値の範囲は [0, 1] の有限値です。範囲外・非有限は `std::invalid_argument` にします。

## seed と再現性

- seed は次の順で混ぜて作ります。`global_seed` を混ぜ、`participant_id`・`game_id`・`ply`・`component_id` を順に加えて混ぜます。混ぜ方は splitmix64 です。
- 仕様の和（`global + participant + game + ply + component`）は、値の組み合わせで衝突します（例: participant 1・game 0 と participant 0・game 1）。そのため、各値を順に混ぜる方式にしました。
- 抽選ごとに乱数源を作るので、同じ入力なら前の呼び出しに関係なく同じ結果になります。
- 乱数の版は `mt19937_64_mod_v1` です。乱数を候補数で割った余りで添字を決めます。標準ライブラリの分布関数は実装ごとに結果が違うため使いません。

## 入出力

- 入力: 局面（変更しない）、合法手の列（重複なし）、`game_id`、`ply`、評価器、preset または閾値、`RandomSeedKey`。
- 出力: `RandomDecision`
  - `selected`: 選んだ手（合法手が無ければ `nullopt`）
  - `candidates`: 抽選の対象
  - `excluded`: 悪手として除外した手（Uniform では空）
  - `least_bad_fallback`: 全手が悪手だったかどうか
  - `probability`: 選んだ手の確率
  - `seed`、`evaluator_name`、`rng_version`
- 評価器が契約に反する結果を返したら、`validate_evaluation` の `std::invalid_argument` をそのまま返します。

## Random Family の追加方式（R2・R3・R4・R5）と測定

RandomAvoid 以外の方式は、評価値や最善手を入力に受け取る純粋関数として実装します。評価器には依存しません。

- Softmax（R2）: `P(a|s) = softmax(score(a) / T)`。温度 `T` は有限かつ 0 より大きい値です。評価値の件数が合法手と違う場合や非有限の場合は拒否します。候補は合法手全体です。
- Epsilon-Greedy（R4）: 確率 `1 - epsilon` で最善手、残りの確率で合法手から一様に選びます。最善手の確率は `1 - epsilon + epsilon / n`、他の手は `epsilon / n` です。
- Rank（R5）: 順位 `r`（0 が最善）の手を `exp(-lambda * r)` の正規化確率で選びます。`lambda = 0` は一様です。
- Top-K（R3）: 評価上位 `K` 手だけから等確率で選びます。`K` が候補数以上なら全候補が対象です。`K` は 1 以上の整数で、0 は `validate_family_config` が拒否します。候補（candidates）は上位 `K` 手です。
- 乱数: 実数は mt19937_64 の上位53ビットから作ります（処理系に依存しない作り方。版は `mt19937_64_unit_v1`）。seed は `derive_seed` と同じものです。
- 設定スキーマ（`RandomFamilyConfig`）: 方式の種類と、各方式のパラメータ（`avoid_preset`・`temperature`・`epsilon`・`lambda`）を持ちます。範囲外の値は `validate_family_config` が拒否します。方式の provenance 名は `pure_uniform_random_v1`・`pure_random_avoid_v1`・`pure_softmax_move_sampling_v1`・`pure_epsilon_greedy_v1`・`pure_rank_sampling_v1`・`pure_topk_random_v1` です。
- RandomnessBudget: 抽選分布のエントロピー（nat）、`KL(greedy || policy) = -log p(最善手)`、後悔量（最大の評価値との差）を、対局全体で累積します。候補が2手以上で確率が1つに決まらない抽選を stochastic として数えます。

## 実装の場所

- `tools/random_avoid/include/kadoka/random_avoid/random_avoid.hpp`
- `tools/random_avoid/src/random_avoid.cpp`
- `tools/random_avoid/include/kadoka/random_avoid/random_family.hpp`
- `tools/random_avoid/src/random_family.cpp`
- `tests/random_avoid_test.cpp`（CMake の `random_avoid_test`）
- `tests/random_family_test.cpp`（CMake の `random_family_test`）

## 仕様不足（#207）

以下は本文に定義が無いため、推測で実装していません。設計書に決めてから実装します。

- R6 Confidence: `f(uncertainty, candidate_gap, disagreement)` の f と、各量（不確かさ・候補差・評価器の不一致）の定義が不足です。
- R7 Phase: opening・middlegame・endgame の境界（手数または駒数の基準）と、phase ごとの randomness の値が不足です。
- R9 Evaluator Mix: 評価器の集合、Dirichlet の alpha、重みの保存方法が不足です。
- R10 Persona: persona の候補集合と、各 objective の重みが不足です。
- Top-K の adaptive（K の決め方）: 基準（評価差・候補数など）が不足です。固定 K のみ実装しています。
- Epsilon-Greedy の schedule（phase 依存・confidence 依存・game-count decay）: 式と基準が不足です。固定 epsilon のみ実装しています。

## 未実施（依存先）

- Material・KingSafety・Tactical・Balanced・Mobility の評価軸 variant: 現状は駒損の参照評価器（`rule_based_material_loss`）だけがあります。他の評価軸は、手作りの評価器の特徴量が必要なため未実施です（依存: #206）。
- RandomAvoid-Mix（重みのサンプリング）: 将来拡張です。重みの保存と再現の方式を決めてから扱います（依存: 上記の variant）。
- Confidence（R6）: 仕様不足です。`Randomness(s) = f(uncertainty, candidate_gap, disagreement)` の f と、各量の定義が本文にありません。
- Phase（R7）: 仕様不足です。opening・middlegame・endgame の境界と、各 phase の randomness の値が本文にありません。
- Search-Budget（R8）: 探索の深さ・ノード数の供給元（探索器の I/F）が未実装です（依存: 探索器の I/F）。
- Evaluator Mix（R9）: 依存（評価器の集合と Dirichlet の alpha）が仕様不足です。
- Persona（R10）: persona の候補集合と各 objective の重みが仕様不足です。
- Opening（R11）・Branch（R12）: 定跡と対局の流れの接続が必要なため未実施です（依存: 定跡・対局駆動）。
- Top-K（R3）の参加者接続: 関数と設定は実装済みです。既存の `TopKSelector`（`tools/move_selector`）とは未接続で、参加者としての登録は未実施です（依存: 参加者登録）。
- ParticipantRegistry への登録、provenance の保存先、対局への組み込み: 未実施です（依存: リーグの参加者登録）。
- Strength × Diversity のベンチマーク、同一相手・同一 seed group での variant 比較、ダッシュボード: 未実施です（依存: #323 と対局データ）。

## テスト

- `random_family_test` は次を確かめます。
  - 設定スキーマの既定値・方式の名前・温度 0、非有限値、epsilon の範囲外、負の lambda の拒否
  - Softmax の確率が `exp(score / T)` の正規化と一致し、同じ入力で同じ手になること、温度が大きいと一様に近づき小さいと最善に寄ること
  - Softmax の件数不一致・非有限の評価・温度 0 の拒否と、合法手が無いときの `nullopt`
  - Epsilon-Greedy で epsilon 0 は常に最善、epsilon 1 は確率 1/n、最善手と他の手の記録確率
  - Rank で lambda 0 は一様、lambda 1 は正規化された `exp(-r)`、負の lambda の拒否
  - Top-K で K が件数以上なら全候補、K 手の外は選ばれず確率が `1 / K`、同じ seed で再現、K が 0 の拒否
  - エントロピー（一様は log n）・KL（-log p(最善)）・後悔量・累積と stochastic の件数
- `random_avoid_test` は次を確かめます。
  - preset の閾値と名前
  - seed が決定的で、各要素で変わること
  - Uniform の候補が全合法手で、同じ seed で同じ手になること
  - 閾値以上の手が除外され、確率が `1 / |C|` になること
  - 全手が悪手のとき least-bad 集合から選ぶこと（同点は全部候補）
  - 信頼度が足りない手は除外されないこと
  - 合法手が空のとき `nullopt` になること
  - 不正な設定と空の評価器が拒否されること
  - 駒損の参照評価器で平手の初形は悪手が無いこと
