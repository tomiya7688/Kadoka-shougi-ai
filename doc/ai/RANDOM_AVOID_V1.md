# RandomAvoid 悪手回避強度付きランダム v1

- 目的: 明らかな悪手を除いた合法手から一様に選ぶ「RandomAvoid」の純粋な選択規則と、悪手回避の強度（閾値）の I/F を定めます。
- 状態: 現行（v1、純粋部分のみ実装。対局への接続は未実装）
- 最終確認日: 2026-12-23

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

RandomAvoid は、合法手のうち badness が閾値未満の手（安全候補）から、seed で決まる一様抽選で1手を選ぶ方式です。安全候補が無い局面では、badness が最小の手（least-bad）を選びます。目的は強さではなく、明らかな悪手を避けつつ棋譜の多様性を作ることです。

- 悪手の判定は [悪手評価 I/F](katai_yatsu/BAD_MOVE_EVALUATOR_V1.md) の `BadMoveEvaluation`（合法手ごとの badness と confidence）に任せます。本ページは閾値と選択規則だけを定めます。
- 強度は `loose`・`standard`・`strict` の3段階です。閾値の数値は調整対象です（調整対象: #207）。
- 実装は `tools/bad_move_evaluator/`（`random_avoid.hpp` と `random_avoid.cpp`）に置きます。局面・合法手生成・対局には依存しません。
- 同じ seed と同じ入力列なら、同じ手の列を返します。

## 選択規則

入力は、入力と同じ順序で並んだ合法手ごとの評価の列 `E` です。閾値を `t` とします。

1. 各評価の `badness` と `confidence` が有限かつ `[0, 1]` でなければ `std::invalid_argument` で拒否します。
2. `E` が空なら `nullopt` を返します。
3. 安全候補 `C = { a ∈ E | badness(a) < t }` を入力の順に集めます。
4. `C` が空でなければ、`C` から一様に1手を選びます。
5. `C` が空なら、badness が最小の手を選びます（least-bad）。同点は入力で先の手を選びます。

選択結果には、選んだ手、安全候補の件数（`candidate_count`）、least-bad に落ちたかどうか（`least_bad_fallback`）を含めます。これは provenance と後の分析に使います。

## 強度（閾値）

| 強度       | 閾値 `t` | 意味                                       | 調整       |
| -------- | ------ | ---------------------------------------- | -------- |
| loose    | 0.9    | 飛車・龍相当（駒損 9 点以上）の手だけを悪手とみなす              | #207 で調整 |
| standard | 0.5    | 金相当以上（駒損 5 点以上）の手を悪手とみなす。既存の安全手選択の既定値と同じ | #207 で調整 |
| strict   | 0.1    | 駒損が1点（歩相当）でもあれば悪手とみなす                    | #207 で調整 |

- badness は `駒損 ÷ 10`（既定の full_loss_value）です。よって、閾値の桁は駒の価値（歩 1、香・桂 3、銀・金 5、角 8、飛・龍 10 以上）に対応します。
- 閾値を任意の値（`[0, 1]` の有限値）で指定することもできます。範囲外と非有限は拒否します。
- 閾値を 0 にすると安全候補は無くなり、常に least-bad に落ちます。

## I/F

- `AvoidStrength`（`loose`・`standard`・`strict`）、`avoid_threshold(strength)`、`avoid_strength_name(strength)` を提供します。
- `RandomAvoidSelector`: 閾値（または強度）と seed で作ります。`select(evaluation)` で `RandomAvoidChoice`（または `nullopt`）を返し、`threshold()` で閾値を返します。
- 乱数は `std::mt19937_64` を使い、剰余で引きます。`std::uniform_int_distribution` は処理系ごとに結果が変わるため使いません。

## 既存との関係

- [TopK 選択](../training/MOVE_SELECTOR_V1.md) は評価の上位 K 手から選びます。RandomAvoid は閾値で切り、閾値の内側を一様に選びます。
- `select_safe_move`（悪手評価 I/F）は安全候補の中で最小 badness を選びます。RandomAvoid は同じ安全候補の中で一様に選びます。
- [悪手ラベル生成器](../training/BAD_MOVE_LABEL_GENERATOR_V1.md) の RandomAvoid の行（`pure_random_avoid`）は、この閾値を使う候補の利用者です。

## 未実装（依存先）

| 項目                                                     | 状態  | 依存先                                                                 |
| ------------------------------------------------------ | --- | ------------------------------------------------------------------- |
| 局面ごとに badness を求めて RandomAvoid を対局で指す（Engine 派生）       | 未実装 | 対局評価と Core の Engine I/F（対局接続）                                       |
| 評価器の variant（Material・KingSafety・Tactical・Balanced）    | 未実装 | 評価器の variant 実装（badness の算出元）                                       |
| 対局ごとの seed（global_seed・participant・game・ply・component） | 未実装 | 対局の game_id と ply（対局評価側）と参加者登録（[参加者登録](PARTICIPANT_REGISTRY_V1.md)） |
| RandomnessBudget・dataset provenance への保存               | 未実装 | 対局の記録（provenance）                                                   |
| 強度ごとの多様性・品質の比較（benchmark）                              | 未実装 | 対局の大量実行（対局評価側）                                                      |

## テスト観点

- 同じ seed と同じ入力列で、同じ手の列になること。
- 安全候補が閾値未満の手だけに限られ、閾値ちょうどの手は除かれること（strict では badness 0.1 が除かれる）。
- 安全候補が無い時は least-bad の手を選び、同点は入力で先の手を選ぶこと。
- 強度を変えると安全候補の件数が変わること。
- 不正な閾値、badness、confidence（非有限・範囲外）が拒否されること。
- 空の評価では `nullopt` を返すこと。

## 実装場所

- 宣言: `tools/bad_move_evaluator/include/kadoka/bad_move/random_avoid.hpp`
- 実装: `tools/bad_move_evaluator/src/random_avoid.cpp`（CMake の `kadoka_shogi_bad_move_evaluator`）
- テスト: `tests/random_avoid_test.cpp`（CMake の `random_avoid_test`）
