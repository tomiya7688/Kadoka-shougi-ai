# フンコロガシ v1

- 目的: Issue #342 のフンコロガシ（間宮久夢流を核とする入玉志向の Oddball 公式AI）について、Core・探索・学習に依存せず作れる純粋な評価部分の仕様と、完了条件ごとの達成状況を定めます。
- 状態: v1 純粋部分のみ実装（探索・学習・対局評価への接続は未実装）
- 最終確認日: 2026-12-24

## 要約

フンコロガシの評価式のうち、呼び出し側が与えた数値だけから計算できる部分を `kadoka::fumkorogashi` の純粋関数として実装します。入玉評価（EnteringKingValue）、玉の能動価値（ActiveKingValue）、前進回廊のスコア（CorridorScore）、王手の税（CheckTax）、同一性スコア（IdentityScore）、前進判定、同一性制約の下での候補選択を含みます。あわせて、棒玉の状態（Dung Beetle State）、データ区分（Dataset buckets）、間宮久夢流の段階（Kyumu State）、資料の由来の層（Historical Reconstruction Dataset）、相手の棒玉殺しの分類（Anti-Bougyoku population）の列挙と固定名を `state_labels.hpp` で与えます。Core の局面・合法手・探索、学習データ、対局評価には依存しません。経路探索、退却の判断、詰み探索予算、λ の自動調整、GUI は依存先の接続後に行います。

## 目的と非目標

- 目的: 入玉を勝利へ変換するための評価値を、成分ごとに説明可能な形で計算すること（Issue #342 の EnteringKingValue 等の式どおり）。
- 目的: 棒玉の同一性（strategy_identity）を満たす候補の中で、WinValue と IdentityScore の重み付き和が最大の手を、安全下限の制約の下で選ぶこと。
- 非目標: 勝率の最大化そのものを本モジュールで行うこと。入玉の成立・宣言・持将棋の判定は適用ルールに従い、本モジュールでは扱いません。

## 実装範囲

| 関数                          | 式                                                                                                                                                                                                                                              | 入力の範囲             |
| --------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------- |
| `entering_king_value`       | 正の7成分（entry_probability・survival_after_entry・enemy_camp_mobility・piece_point_retention・supporting_piece_penetration・declaration_feasibility・opponent_mate_difficulty）の和から減点3成分（entry_trap_risk・material_deficit・counter_declaration_risk）の和を引く | 全成分 [0, 1]        |
| `active_king_value`         | 正の6成分の和から減点4成分の和を引く                                                                                                                                                                                                                            | 全成分 [0, 1]        |
| `corridor_score`            | 正の4成分の和から減点3成分の和を引く                                                                                                                                                                                                                            | 全成分 [0, 1]        |
| `check_tax`                 | 4成分の和                                                                                                                                                                                                                                          | 0 以上              |
| `identity_score`            | 3成分の和                                                                                                                                                                                                                                          | 0 以上              |
| `should_push_forward`       | forward_value > tax のときだけ true（同値は押さない）                                                                                                                                                                                                        | 有限値               |
| `dung_beetle_state_name`・`dataset_bucket_name` | 棒玉の状態（11値）とデータ区分（12値）の固定名（NEST・ENTRY など）を返す。範囲外は拒否 | 列挙値 |
| `kyumu_state_name`・`historical_layer_name`・`anti_bougyoku_exploit_name` | 間宮久夢流の段階（12値）、由来の層（6値）、棒玉殺しの分類（9値）の固定名（DREAM_SEED・SOURCE_CONFIRMED・MATING_NET など）を返す。範囲外は拒否 | 列挙値 |
| `select_identity_candidate` | 制約の内側かつ tactical_safety ≥ 安全下限の候補から WinValue + λ × IdentityScore が最大の添字を返す。同点は添字の小さい方                                                                                                                                                          | λ ≥ 0、安全下限 [0, 1] |

成分は既定の重み 1.0 で合計します。範囲外・非有限・負（該当する成分）は `std::invalid_argument` で拒否します。

## 数値の根拠

- 式の係数は Issue #342 に明記がないため、重みは全成分 1.0 としました（式そのものに係数が無い）。
- 安全下限 `kDefaultSafetyFloor = 0.5` は、既存の類似実装 `bad_move_evaluator` の `SafetySelectionConfig::unsafe_threshold`（0.5）と同じ桁に合わせました（#342）。
- λ は Issue #342 で「自動調整」とされており、固定値を定めません。呼び出し側が引数で与えます。

## 名前表の既定値

- Kyumu State は Issue #342 の一覧（12 項目）を 12 値にそろえました。一覧の `RETREAT/RETRY` は 1 項目として書かれているため、既定では `RetreatRetry`（`RETREAT_RETRY`）の 1 値に統合しました（#342）。
  - 退けた案: `Retreat` と `Retry` の 2 値に分ける案。段階の定義が無く、どちらを先に入れるかの根拠も無いため退けました。統合名は仮の値なので、対局評価で区別が必要になった時点で分けます（#342）。
- 由来の層は Issue #342 の層 1 から 6 を宣言順と一致させました（SOURCE_CONFIRMED から WEIRD_DEVIATION）。
- 棒玉殺しの分類は Issue #342 の一覧（9 項目）をそのまま 9 値にしました。分類を増やす時は列挙と名前の関数を同時に直します。

## 仕様不足（#342）

Issue #342 の本文に式・規則が無いため、推測では作らず次の項目を未実装のままにします。

- Escort System の護衛評価（escort coverage・mobility・sacrifice value・retreat lane preservation・congestion）の結合式と重み: 成分名だけがあり、式が無い。

- King-Forward Territory の `K(position) = BougyokuAffinity` の結合式: 特徴量の列挙はあるが、重みと結合方法が無い。
- Dung Beetle State の状態遷移規則: 状態名だけがあり、どの条件でどの状態へ移るかが無い。
- Dataset buckets への振り分け規則: 区分名だけがあり、局面をどの区分へ入れるかが無い。
- Kyumu State の段階遷移規則: 段階名だけがあり、どの条件でどの段階へ移るかが無い。
- 由来の層（provenance）の付与規則: 層の名前だけがあり、原典由来とAI生成派生をどの条件で判定するかが無い。
- Anti-Bougyoku population の攻め方の探索規則: 分類名だけがあり、各分類の探索・検出の方法が無い。
- Tactical Retreat の退却条件、retreat_correctness・second-advance success・trapped-king rate 等の指標の分母と定義: 数式が無い。
- λ の自動調整の方法: 「自動調整」とだけあり、アルゴリズムと目標が無い。
- Mate Horizon の予算増加量と王手優先の順序: 具体値・規則が無い。

## 未実装（依存先）

- 前進回廊の経路グラフ（辺の列挙・合法な玉の移動・安全の予測）: 依存は #217 Core（合法手・局面）。
- Mate Horizon（詰み探索の予算増加、王手優先探索）: 依存は探索（Core 接続後）。
- Tactical Retreat / Second Advance（退却の判断と再前進の学習）: 依存は探索と対局評価。
- λ の自動調整、retreat_correctness 等の指標: 依存は学習と対局評価。
- Anti-Bougyoku population（相手の棒玉殺し探索）と Constrained Supremacy benchmark: 依存は対局評価と Registry 接続。
- 固有 AI としての Registry 登録、Pure/Reference 参照AI（pure_bougyoku_policy_v1 等）、#323 の GUI 表示、Merry Slime 連携: 依存は Core 接続後の AI 本体と対局評価。

## 完了条件の達成状況

- [x] EnteringKingValue の式（`entering_king_value`）: 実装済み・試験あり。Core 接続前の数値の式のみ。
- [x] ActiveKingValue（`active_king_value`）: 実装済み・試験あり。
- [ ] King-Forward Territory: 未実装。結合式が仕様不足（上記）。依存: #217 Core の局面と玉の位置。
- [ ] Forward Corridor: 式（`corridor_score`）のみ実装済み。経路グラフは未実装（依存: #217 Core）。
- [ ] Escort System: 未実装（依存: Core の駒配置）。
- [x] Check Economy の式（`check_tax`・`should_push_forward`）: 実装済み・試験あり。王手の列挙は未実装（依存: #217 Core）。
- [ ] Mate Horizon: 未実装（予算の規則が仕様不足。依存: 探索）。
- [ ] Tactical Retreat / Second Advance: 未実装（退却条件が仕様不足。依存: 探索と対局評価）。段階名 `RETREAT_RETRY` と棒玉の状態 `SECOND_ADVANCE` の名前のみ実装済み。
- [x] Identity Constraint の選択（`select_identity_candidate`）: 実装済み・試験あり。λ の自動調整は未実装（依存: 対局評価）。
- [ ] Anti-Bougyoku population: 攻め方の分類名（`anti_bougyoku_exploit_name`）のみ実装済み。探索・hard dataset への記録は未実装（依存: 対局評価）。
- [ ] Constrained Supremacy benchmark: 未実装（依存: 対局評価と Registry）。
- [ ] Pure/Reference: 未実装（依存: Core 接続後の AI 本体）。
- [ ] #323 Oddball visualization: 未実装（依存: #323 GUI）。
- [ ] Merry Slime stress-test integration: 未実装（依存: 対局評価）。

## 試験

- `tests/fumkorogashi_scoring_test.cpp`（`fumkorogashi_scoring_test`）: 各式の和差、同値の扱い、同一性制約・安全下限・λ・同点・対象無し、不正入力（NaN・無限大・範囲外・負）の拒否を確かめます。
- `tests/fumkorogashi_labels_test.cpp`（`fumkorogashi_labels_test`）: 棒玉の状態・データ区分・久夢流の段階・由来の層・棒玉殺しの分類の固定名が全値で重複せず、個数の定数と一致し、範囲外を拒否することを確かめます。
- 試験は Release でも評価するため、`assert` を使いません。

## 関連

- 索引: [doc/README.md](../README.md)
- 対象Issue: #342（フンコロガシ）。依存: #217 Core、#323 GUI、#16 Merry Slime。
