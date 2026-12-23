# RandomAvoid（悪手回避付きランダム）v1

- 目的: 明らかな悪手を除いてから一様に抽選する RandomAvoid（R1）と、全合法手から一様に抽選する Uniform（R0）を、対戦データを生成する参加者の方式として定めます。
- 状態: 一部実装（R0・R1・seed 再現性・悪手評価器の差し替えを実装。評価軸の variant・Random Family の残りの方式・ベンチマークは未実装）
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

## 実装の場所

- `tools/random_avoid/include/kadoka/random_avoid/random_avoid.hpp`
- `tools/random_avoid/src/random_avoid.cpp`
- `tests/random_avoid_test.cpp`（CMake の `random_avoid_test`）

## 未実施（依存先）

- Material・KingSafety・Tactical・Balanced・Mobility の評価軸 variant: 現状は駒損の参照評価器（`rule_based_material_loss`）だけがあります。他の評価軸は、手作りの評価器の特徴量が必要なため未実施です（依存: #206）。
- RandomAvoid-Mix（重みのサンプリング）: 将来拡張です。重みの保存と再現の方式を決めてから扱います（依存: 上記の variant）。
- Softmax（R2）・Epsilon-Greedy（R4）・Rank（R5）・Confidence（R6）・Phase（R7）・Search-Budget（R8）・Evaluator Mix（R9）・Persona（R10）・Opening（R11）・Branch（R12）: 未実施です。
- Top-K（R3）: 既存の `TopKSelector`（`tools/move_selector`）があります。本文書の参加者とは未接続です（依存: 参加者登録）。
- ParticipantRegistry への登録、provenance の保存先、対局への組み込み: 未実施です（依存: リーグの参加者登録）。
- Strength × Diversity のベンチマーク、同一相手・同一 seed group での variant 比較、ダッシュボード: 未実施です（依存: #323 と対局データ）。
- RandomnessBudget（確率的な判断の回数や累積の悪さ）: 未実施です。

## テスト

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
