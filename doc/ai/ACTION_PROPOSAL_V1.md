# Action Proposal v1

- 状態: v1（依存しない核の実装）。Sampled subset の抽出（`sample_action_subset`）と sampled subset 上の方策改善（`improve_sampled_policy`）を追加しました。探索との接続と対局での比較は未実装です（依存: #221、#210）。
- 親の Issue: [#222](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/222)（親 #205、関連 #210 #213）
- 最終確認日: 2026-12-24

## 要約

Action Proposalは、合法手のうち事前確率（policyの評価）の高い手だけを候補集合として提案し、探索がその候補集合を重点的に評価できるようにします。候補集合の外からも一定の確率で1手を監査対象に加え、不確実性が高い局面では候補集合を広げます。対象は汎用の整数 `action_id` と事前確率だけで、将棋・チェス・麻雀・Tetrisの盤面には依存しません。

## 目的と利用

巨大な候補手空間を全列挙せずに探索するため、Sampled MuZeroの考え方（sampled action subsets上での policy improvement）を、候補集合の作り方の部品として切り出します。

利用側は、局面の合法手と事前確率を `ActionPrior` の列にし、局面の不確実性と再現用の seed を `ProposalRequest` に入れて `propose_actions` を呼びます。戻り値の `ActionProposal::proposed` と `audited` の和だけを探索が評価します。

uncertainty は [Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md) の `ConfidenceResult::uncertainty`（0から1）をそのまま渡せます。

## 入力と出力

| 項目 | 単位・範囲 | 説明 |
| --- | --- | --- |
| `ActionPrior::action_id` | `uint32_t`、局面内で一意 | 合法手の識別子 |
| `ActionPrior::prior` | 有限、0以上 | policyの事前確率。0以上であれば正規化は要求しない |
| `ProposalRequest::uncertainty` | 0から1の有限値 | 局面の不確実性 |
| `ProposalRequest::seed` | `uint64_t` | 監査の抽選の再現用 seed |
| `ActionProposal::proposed` | 事前確率の高い順 | 提案集合。同点は `action_id` の昇順 |
| `ActionProposal::audited` | 提案外の1手、または無し | 監査手 |
| `ActionProposal::expanded` | bool | uncertaintyが閾値以上で拡張したか |
| `evaluation_size()` | 整数 | 提案集合と監査手の和 |
| `reduction_ratio()` | 0から1 | 評価手数 / 合法手数。候補削減の比較に使う |

## 処理

1. 設定・uncertainty・合法手を検証します。合法手が空、事前確率が負または非有限、`action_id` が重複する場合は `std::invalid_argument` を送出します。
2. 事前確率の高い順（同点は `action_id` の昇順）に並べます。
3. uncertainty が `uncertainty_threshold` 以上なら `expanded_size`、未満なら `base_size` を提案数にします。合法手数を超える分は合法手数で止めます。
4. 乱数（`std::mt19937_64`、seed固定）で監査確率を判定します。判定が成立し、提案外の手があれば、提案外から一様に1手を選びます。

乱数の値は `next_unit`（上位53bitを2の53乗で割る）と `next_index`（拒否法）で作ります。標準の分布クラスは処理系で値が変わるため使いません。同じ入力と seed なら同じ結果を返します。

## Sampled subset の抽出と方策改善（v1 追加）

Sampled MuZero の「sampled action subset 上での policy improvement」の純粋な部品です。盤面や探索に依存しません。

### `sample_action_subset`（Gumbel-top-k）

- 各合法手の事前確率に比例する重みで、重複なしに `subset_size` 手を選びます。
- 方法: 事前確率が正の手ごとに一様乱数 `u`（0と1を含まない）から Gumbel 雑音 `-log(-log(u))` を作り、`log(事前確率) + 雑音` の大きい順に上位を取ります。Gumbel-max の性質により、1手だけを選ぶ場合の確率は事前確率に比例します。
- 事前確率0の手は選ばれません。候補が `subset_size` に足りなければ、正の事前確率の全手を返します。
- 戻り値は `action_id` の昇順です（集合として扱うため）。同じ入力と seed なら同じ結果です。
- 退けた案:
  - 事前確率の上位 k（決定的）: 多様性が無く、監査や探索の分散を作れないため退けました。
  - 事前確率に比例する復元抽出: 同じ手の重複を除く処理が必要になり、サンプル数が実効的に減るため退けました。

### `improve_sampled_policy`

- サンプルした各手の logit を `log(事前確率) + Q値 / 温度` とし、最大値を引いてから指数を取り、和で割って確率にします。戻り値は入力と同じ順序で、確率の和は1です。
- 温度を下げると、最大 Q 値の手に集中します。温度が0以下、Q値・事前確率が非有限、logit が非有限（オーバーフロー）の場合は `std::invalid_argument` です。
- Q値の正規化（min-max）や訪問回数による重みは含めません。探索の Q 値の出し方（依存: #210）が決まってから決めます。
- 温度の既定値 `1.0` は仮の値です（#222）。本文に数値の指定が無いため置いた値で、Q値の尺度によって効き方が変わります。退けた案は、Q値を正規化して温度を固定する案（探索の尺度が未確定のため未採用）です。見直しは対局での比較（依存: #221、#210）で行います。

## 既定値

| 設定 | 既定値 | 意味 |
| --- | --- | --- |
| `base_size` | 8 | 通常時の提案数 |
| `expanded_size` | 24 | 不確実性が高い時の提案数 |
| `uncertainty_threshold` | 0.5 | 拡張する uncertainty の下限 |
| `audit_probability` | 0.1 | 提案外から1手を監査する確率 |
| `improve_sampled_policy` の `temperature` | 1.0（仮の値、#222） | Q値の重みの温度 |

既定値は、本文に数値の指定が無いため、v1 の核が動くことを確かめるための値です。根拠は次のとおりです。

- 候補数 8 は、通常時の評価手数を小さく保つための値です。
- 拡張後は 24 へ約3倍に広げます。不確実性が高い局面だけ広げる方針を表すための値です。
- 監査確率 0.1 は、提案外の手をおおむね10局面に1回、確かめるための値です。

これらは実測による最適値ではありません。強さへの効果は未確認です。見直しは、将棋・チェス・麻雀の候補手削減と Tetris の配置候補削減の比較（未実施、依存: #221、#208、#210）で行います。

## 監査と拡張の意図

- 監査は提案外から最大1手だけを加えます。提案の外に、policy が低く評価した有望な手が残る可能性を確かめるためです。
- 拡張は uncertainty が高い時だけ行います。policy の判断に自信が無い局面で、評価する手を増やすためです。
- 合法手数が提案数以下の局面では、全合法手を提案し、監査は行いません。

## 完了確認

`kadoka_action_proposal_test`（CTest 名 `kadoka_action_proposal_test`）は次を検査します。

- 事前確率の順序と同点の `action_id` 昇順
- uncertainty の閾値での拡張と、合法手数での打ち切り
- 監査確率1で提案外からだけ選ばれ、提案外の全手が対象になること
- 同じ seed で同じ結果、監査確率0.5で頻度が約半数になること
- 評価手数と削減率
- 合法手の空、負の事前確率、重複 ID、不正な設定、範囲外の uncertainty の拒否
- サンプルの個数、事前確率0の除外、同じ seed での再現、候補が足りない時の全返却、事前確率1:9の選択頻度（2000回で1700から1900）
- 改善方策の確率の和1、事前確率比例（Q値が同じ時）、Q値の単調性、低温での集中
- 不正入力（subset_size が0、正の事前確率が無い、Q値・温度・logit の非有限、重複）の拒否

`kadoka_shogi_action_proposal` は標準ライブラリだけに依存するライブラリとして通常のC++ビルドに含まれます。

## 未実装（依存）

- 探索が `proposed` と `audited` だけを重点評価する連携（依存: #210 の探索 Strategy）。
- policy から事前確率を作る部分（依存: #221 の MuZero 系 policy）。
- 探索のQ値を `SampledAction::q` に入れ、改善方策で探索の行動を選ぶ連携（依存: #210）。温度の既定値の見直し（依存: #221、#210）。
- 将棋・チェス・麻雀の候補手削減、Tetris の配置候補削減の比較（依存: 各ゲームの合法手列挙と対局評価、#208 の Game Adapter 契約）。
