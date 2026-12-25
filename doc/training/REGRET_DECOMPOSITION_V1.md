# Regret Decomposition v1

- 状態: v1 仕様（純粋部分のみ。情報源の合成は [REGRET_FACTOR_MERGE_V1](../ai/REGRET_FACTOR_MERGE_V1.md) で定義）
- 最終確認日: 2026-12-24

## 要約

悪手の損失（後悔）を、複数の要因（読み抜け・危険の見落とし・評価の誤りなど）の寄与に分解する純粋な計算を提供します。寄与の合計が損失と許容誤差内で一致することを検査し、損失全体に占める各要因の割合（非負・合計1）を求めます。要因の判定の学習・局面の解析・Core への接続は未実装です（依存: 学習基盤 / Core）。

## 目的と範囲

Issue #280 は、「なぜ悪手だったか」を要因ごとに分けて学ぶことを目的にします。分けた結果は、Integrated Model の診断や specialist 学習の材料になります。

対象は次の 3 点です。

- 要因ごとの寄与の定義（要因名と値の組）
- 寄与の合計の検査（合計が損失と許容誤差内で一致する）
- 寄与の割合の計算（非負・合計1）

要因の判定（どの要因がどれだけ効いたかを推定する処理）、局面の解析、Core への接続は対象外です。これらは「未実装（依存: 学習基盤 / Core）」とします。

## 既存実装との関係

- 損失の算出は、既存の `kadoka::minimax_regret::realized_regret`（`tools/minimax_regret`）を再利用します。新しい後悔の式は作りません。
- 悪手の深刻度と理由の名前（`eval_drop` / `material_loss` / `king_safety_drop`）は、悪手ラベル（[BAD_MOVE_LABEL_GENERATOR_V1](BAD_MOVE_LABEL_GENERATOR_V1.md)）の定義を参照し、本モジュールでは依存しません。要因名は呼び出し側が決めます。
- 配分の考え方は [BLAME_ASSIGNMENT_V1](BLAME_ASSIGNMENT_V1.md) と似ていますが、こちらは手の間の配分ではなく、1つの損失を要因の間で分ける点が異なります。

## API

`tools/regret_decomposition/include/kadoka/regret_decomposition/regret_decomposition.hpp` が次を提供します。

- `FactorContribution {factor, value}`: 要因名と寄与の大きさ。`value` は 0 以上の有限値です。
- `FactorShare {factor, share}`: 要因名と割合。
- `DecompositionConfig {tolerance}`: 合計と損失の差の絶対値の上限です。既定値は `1e-9` です。この桁は `dataset_split` の比率の許容誤差（`kRatioTolerance`）と `risk_search` の件数の許容誤差（`kCountTolerance`）に合わせました。
- `total_loss_of_move(hindsight_best_value, played_value)`: `realized_regret` で損失を求めます。差が負なら `std::invalid_argument` にします。
- `validate_decomposition(total_loss, contributions, config)`: 損失と許容誤差が 0 以上の有限値か、要因名が空でなく一意か、寄与が 0 以上の有限値か、寄与の合計と損失の差が許容誤差以下かを検査します。
- `compute_shares(total_loss, contributions, config)`: 検査の後、寄与を寄与の合計で割り、入力と同じ順序で割合を返します。
- `EvidenceSource`、`canonical_factor_names`、`is_canonical_factor`、`SourcedDecomposition`、`MergePolicy`、`merge_source_shares`: 複数の情報源の寄与を重みつきで合成する契約です。詳細は [REGRET_FACTOR_MERGE_V1](../ai/REGRET_FACTOR_MERGE_V1.md) を参照してください。

## 規則

1. 損失は 0 以上の有限値とします。負の損失は後知恵の最善の定義と矛盾するため拒否します。
2. 寄与は 0 以上の有限値とします。寄与の負の値は、損失の内訳として意味を持たないため拒否します。
3. 要因名は空でなく、同じ分解の中で一意とします。同じ名前が 2 つあると割合の対応が曖昧になります。
4. 寄与の合計と損失の差の絶対値が `tolerance` 以下なら一致とみなします。
5. 割合は損失ではなく寄与の合計で割ります。そのため、許容誤差内の差があっても割合の合計は 1 になります。
6. 寄与の合計が 0 の時は割合を定義できないため、空の一覧を返します。損失 0 の手（最善手）は、この場合に当たります。

退けた案: 寄与の合計が 0 の時に全要因を 0 とした一覧を返す案。合計 1 の不変条件を満たせず、呼び出し側が「割合が 0 の要因」と「割合を定義できない」を区別できなくなるため採りません。

## 未対応（Issue #280 の後続）

- 要因の判定（読み抜け・危険の見落とし・評価の誤りなどを、探索や反事実の評価から推定する処理）は、学習基盤の完成後に実装します（依存: 学習基盤）。
- 局面の解析（局面から要因の寄与を計算する処理）と Core への接続は、Core の探索結果を使えるようになってから実装します（依存: Core）。
- 要因名の標準の一覧（material・tactical・risk・mobility・king_safety・shape）は定めました。Integrated Model の仕様が固まった時に見直します。

## テスト

`kadoka_regret_decomposition_test` は、標準の要因名、情報源の合成（重みつき平均、情報源の数と手製の教師の上限、損失との一致）を確かめるほか、割合が入力と同じ順序で非負かつ合計 1 になること、許容誤差内の差を受理し差が大きければ拒否すること、負・非有限・空の名前・重複する名前を拒否すること、寄与の合計が 0 の時に空の割合を返すこと、損失が後知恵の最善との差として求まり負の差を拒否することを確認します。
