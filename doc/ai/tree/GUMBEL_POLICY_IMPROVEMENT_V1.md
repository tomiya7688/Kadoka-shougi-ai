# Gumbel policy improvement v1

- 目的: Gumbel AlphaZero / Gumbel MuZero の根の探索のうち、ニューラルや Core に依存しない純粋部分（Gumbel top-k、Sequential Halving、補完価値、改善後の方策）の仕様を定めます。
- 状態: v1 の純粋アルゴリズムを実装（Issue #232）。ニューラル評価器と Core 局面への接続は口だけ定めた段階で、実体は未実装です。
- 最終確認日: 2026-12-23

## 要約

Gumbel 探索は、少ない simulation 予算でも根の手を改善するための方法です。候補は logits に Gumbel 雑音を足した上位 m 件に絞り、Sequential Halving で半分ずつ減らしながら評価します。最後に、評価済みの平均 Q と未評価の混合価値を sigma で変換して logits に加え、その softmax を改善後の方策にします。この方策は学習の教師に使えます。実装は `kadoka::gumbel`（`tools/gumbel_search`）にあり、局面・合法手生成・ニューラルには依存しません。

## 境界

| 境界 | 役割 | v1 の実装 |
| --- | --- | --- |
| `LeafValueFn` | 根の候補を1回 simulate して value を返す口 | 呼び出し側が与える（未接続） |
| `GumbelProblem` | 根の logits・root_value・simulate をまとめた口 | 純粋関数で受け取る |
| `run_gumbel_search` | 候補の絞り込み・評価・選択・方策の作成 | 本書の仕様 |
| `gumbel_noise` / `top_k_indices` / `plan_sequential_halving` / `mixed_value` / `sigma_transform` / `softmax` | 純粋な部品 | 実装済み |

## 手順

1. `gumbel_noise` で seed から Gumbel(0,1) 雑音を作ります（`std::mt19937_64` の出力だけを使います）。
2. `logits + 雑音` の上位 m 件を候補にします。m は `min(max_considered_actions, simulation_budget, 合法手数)` です。
3. `plan_sequential_halving` の段ごとに、残っている候補を評価します。段の予算は総予算を段数で割った値です。
4. 段の終わりに `logits + 雑音 + sigma(補完価値)` の上位半分を残します。
5. 最後に候補の中で同じスコアが最大の手を選びます。
6. 全合法手の `softmax(logits + sigma(補完価値))` を改善後の方策にします。

予算が0なら評価せず、`logits + 雑音` の最大を選びます。

## 式

- 混合価値: `v_mix = (v_theta + (N / Σπ) · Σπq) / (1 + N)`。N は評価回数の総和、Σ は評価済みの候補についての和です。
- 補完価値: 評価済みは平均 Q、未評価は v_mix です。
- sigma: `sigma(q) = (c_visit + max_visit) · c_scale · q`。

上の式は実装時点の理解に基づきます。原典（Danihelka et al., ICLR 2022, OpenReview bERaNdoegnO）の式との照合は Issue #232 の未解決点です。`c_visit` と `c_scale` の既定値も同じく照合が必要です。

## 未解決の前提

| 前提 | 待っている内容 | 状態 |
| --- | --- | --- |
| ニューラル評価器 | 根の policy logits と value を返す評価器 | 未実装。`GumbelProblem` の口だけを定義 |
| Core 局面への接続 | 合法手の列挙と子局面への遷移を使い、`LeafValueFn` を作る | 未実装 |
| 比較実験 | PUCT と Gumbel を固定 simulations・固定 NN 評価・固定時間で比べる | 未実装 |
| value の正規化 | 補完価値の尺度を min-max で正規化するか | 未実装（value は [-1, 1] を想定） |

## テスト

`tests/gumbel_search_test.cpp`（CTest 名 `kadoka_gumbel_search_test`）が、雑音の決定性、top-k の同点順、段の計画、混合価値の式、少予算での最良手の選択、予算上限、nullopt での停止、同 seed の再現性、不正入力を検証します。
